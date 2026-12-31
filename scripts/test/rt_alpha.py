"""Offline test of rsx_rt_alpha.h (RSX_RT_ALPHA): the holes the rays see in fences and leaves.

  python scripts/test/rt_alpha.py [--runtime scratch/runtime]

 - rtm_block: which texels of random DXT1/3/5 blocks pass, against a plain decoder written here.
 - rtm_mask_blocks: the cells counted by block (RSX_RT_MASK_FAST) against those counted texel by texel, for every
   size from 4 to 2048 and all three formats; prints the time of both for the largest.
 - rtm_card: a program that turns a card to the eye is known, others are not.
 - vpl_run: the texture coordinate of small vertex programs, against running them on random input.
"""
import argparse, os, random, shutil, struct, subprocess, sys, tempfile
from pathlib import Path

HARNESS = r'''
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64; typedef int32_t s32;
typedef struct ID3D12Resource ID3D12Resource; typedef struct ID3D12RootSignature ID3D12RootSignature;
typedef struct ID3D12PipelineState ID3D12PipelineState; typedef struct ID3D12DescriptorHeap ID3D12DescriptorHeap;
#define RTK_NO_GPU
static u32 s_gf_desc[16][4];
typedef struct { u32 fp_addr, vp_hash; } D3D12DrawRecord;
typedef struct { u32 transform_program_start, vp_ucode_bytes; u8 vp_ucode[8192]; float vertex_constants[512][4]; } rsx_state;
#define RSX_MAX_VERTEX_CONSTANTS 512
#define FP_UCODE_MAX 4096
static u8* vm_base;
static int ray_fix_on(void) { return 1; }
static int rt_env_int(const char* n, int d) { (void)n; return d; }
static u64 dxr_hash_u64(u64 h, u64 v) { return (h ^ v) * 1099511628211ull; }
static u32 rsx_fp_read_word(const u8* p) { u32 b = ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3]; return (b << 16) | (b >> 16); }
u32 cellGcmResolveLocated(int l, u32 o) { (void)l; return o; }
#include <time.h>
#include "rsx_rt_alpha.h"
/* The old way, with the switch off. */
static void slow(const RtmTex* t, u32 lw, u32 lh, u8* out) { s_rtk_fast = 0; rtm_mask_make(t, lw, lh, out); s_rtk_fast = 1; }
int main(int argc, char** argv)
{
    FILE* f = fopen(argv[1], "rb");
    static u8 b[1 << 22];
    const size_t n = fread(b, 1, sizeof b, f);
    fclose(f);
    if (argv[2][0] == 'm') {                 /* by block against texel by texel */
        static u8 tex[16 + 2048 * 2048], x[RTM_MASK_BYTES], y[RTM_MASK_BYTES];
        static const u32 F[3] = { 0x86, 0x87, 0x88 };
        u32 bad = 0, cases = 0; double ts[2] = { 0, 0 };
        u64 s = 88172645463325252ull;
        vm_base = tex;
        for (u32 f = 0; f < 3; f++) for (u32 w = 2; w <= 2048; w *= 2) for (u32 h = 2; h <= 2048; h *= 2) for (u32 k = 0; k < 3; k++) {
            const u32 ref = k == 0 ? 128 : k == 1 ? 1 : 255, bs = F[f] == 0x86u ? 8u : 16u, n = (w + 3) / 4 * ((h + 3) / 4) * bs;
            for (u32 i = 0; i < n; i += 8) { s ^= s << 13; s ^= s >> 7; s ^= s << 17; memcpy(tex + 16 + i, &s, 8); if (bs == 16 && !(i & 8) && k == 1) tex[16 + i] = tex[17 + i] = (u8)(s >> 60); }
            const RtmTex t = { 16, F[f], w, h, ref };
            const u32 lw = rtm_log2(w), lh = rtm_log2(h), z = ((1u << (lw + lh)) + 1) / 2;
            memset(x, 0xAA, sizeof x); memset(y, 0xAA, sizeof y);
            clock_t a = clock(); slow(&t, lw, lh, x); clock_t b2 = clock(); rtm_mask_make(&t, lw, lh, y); clock_t c = clock();
            if (w == 2048 && h == 2048) { ts[0] += b2 - a; ts[1] += c - b2; }
            bad += memcmp(x, y, z) != 0; cases++;
        }
        printf("%u %u %.2f %.2f\n", cases, bad, ts[0] * 1000 / CLOCKS_PER_SEC / 9, ts[1] * 1000 / CLOCKS_PER_SEC / 9);
        return 0;
    }
    if (argv[2][0] == 'a') {                 /* format, width, height, ref, then the texels */
        u32 h[4]; memcpy(h, b, 16);
        static u8 out[RTM_MASK_BYTES];
        RtmTex t = { 16, h[0], h[1], h[2], h[3], 0 };
        vm_base = b;
        const u32 lw = rtm_log2(h[1]), lh = rtm_log2(h[2]);
        rtm_mask_make(&t, lw, lh, out);
        for (u32 c = 0; c < (1u << (lw + lh)); c++) printf("%u\n", (out[c >> 1] >> ((c & 1u) * 4u)) & 15u);
        return 0;
    }
    if (argv[2][0] == 'b') {                 /* 24 bytes a case: format, ref, block */
        for (size_t i = 0; i + 24 <= n; i += 24) { u32 h[2]; memcpy(h, b + i, 8); printf("%u\n", rtm_block(b + i + 8, h[0], h[1])); }
        return 0;
    }
    static float C[512][4];                  /* 512 constants, then the program */
    memcpy(C, b, sizeof C);
    if (argv[2][0] == 'c') {                 /* is it a tree's program? */
        static rsx_state st;
        D3D12DrawRecord dr = { 0, 1 };
        memcpy(st.vertex_constants, C, sizeof C);
        st.vp_ucode_bytes = (u32)(n - sizeof C); memcpy(st.vp_ucode, b + sizeof C, st.vp_ucode_bytes);
        s_gf_desc[4][2] = s_gf_desc[9][2] = 0x100u;
        printf("%d\n", rtm_card(&dr, &st));
        return 0;
    }
    VpLin r[2];
    if (!vpl_run(b + sizeof C, (u32)(n - sizeof C), (const float (*)[4])C, 512, 7u + (u32)atoi(argv[3]), r)) { puts("none"); return 0; }
    for (int q = 0; q < 2; q++) printf("%d %.9g %.9g %.9g %.9g %.9g\n", r[q].attr, r[q].k[0], r[q].k[1], r[q].k[2], r[q].k[3], r[q].c);
    return 0;
}
'''

def passes(fmt, ref, b):
    m = 0
    if fmt == 0x86:
        c0, c1 = struct.unpack('<HH', b[:4])
        idx = struct.unpack('<I', b[4:8])[0]
        for t in range(16):
            if c0 > c1 or (idx >> (2 * t)) & 3 != 3: m |= 1 << t
    elif fmt == 0x87:
        q = int.from_bytes(b[:8], 'little')
        for t in range(16):
            if ((q >> (4 * t)) & 15) * 17 >= ref: m |= 1 << t
    else:
        a0, a1 = b[0], b[1]
        a = [a0, a1] + ([((7 - i) * a0 + i * a1) // 7 for i in range(1, 7)] if a0 > a1 else [((5 - i) * a0 + i * a1) // 5 for i in range(1, 5)] + [0, 255])
        q = int.from_bytes(b[2:8], 'little')
        for t in range(16):
            if a[(q >> (3 * t)) & 7] >= ref: m |= 1 << t
    return m

SWZ = 'xyzw'
def src(kind, idx=0, swz='xyzw', neg=0):
    s = {'r': 1, 'v': 2, 'c': 3}[kind] | ((idx if kind == 'r' else 0) << 2) | (neg << 16)
    for i, ch in enumerate(swz): s |= SWZ.index(ch) << (14 - 2 * i)
    return s, kind, idx
NONE = (1, 'r', 0)
def ins(op, mask, a=NONE, b=NONE, c=NONE, out=31, tmp=63, end=0, sca=0):
    inp = next((x[2] for x in (a, b, c) if x[1] == 'v'), 0)
    cn = next((x[2] for x in (a, b, c) if x[1] == 'c'), 0)
    vm = sum(1 << (16 - SWZ.index(ch)) for ch in mask)
    d0 = (tmp << 15) | ((1 << 30) if out != 31 else 0)
    d1 = (op << 22) | (sca << 27) | (inp << 8) | (cn << 12) | (a[0] >> 9)
    d2 = ((a[0] & 0x1FF) << 23) | (b[0] << 6) | (c[0] >> 11)
    d3 = ((c[0] & 0x7FF) << 21) | vm | (out << 2) | (63 << 7) | end
    return struct.pack('<4I', d0, d1 & 0xFFFFFFFF, d2 & 0xFFFFFFFF, d3 & 0xFFFFFFFF)

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--runtime', type=Path, default=Path(os.environ.get('PS3RECOMP_DIR', 'scratch/runtime')))
    a = ap.parse_args()
    rnd = random.Random(5)
    bad = 0
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        (tmp / 't.c').write_text(HARNESS)
        exe = tmp / 't.exe'
        subprocess.run([shutil.which('clang') or r'C:\Program Files\LLVM\bin\clang.exe', '-O2', '-w', '-I', str((a.runtime / 'libs/video').resolve()), str(tmp / 't.c'), '-o', str(exe)], check=True)
        def go(data, *args):
            (tmp / 'd').write_bytes(data)
            return subprocess.run([str(exe), str(tmp / 'd'), *args], capture_output=True, text=True, check=True).stdout.split('\n')
        cases = [(rnd.choice((0x86, 0x87, 0x88)), rnd.randint(1, 255), bytes(rnd.getrandbits(8) for _ in range(16))) for _ in range(20000)]
        got = go(b''.join(struct.pack('<II', f, r) + b for f, r, b in cases), 'b')
        wrong = sum(int(g) != passes(*c) for g, c in zip(got, cases))
        print(f'blocks: {len(cases)} random, {wrong} wrong'); bad += wrong

        n, wrong, old, new = go(b'\0' * 16, 'm')[0].split()
        print(f'{"ok  " if wrong == "0" else "FAIL"} masks by block: {n} textures, {wrong} differ; 2048x2048 {old} ms before, {new} ms now'); bad += int(wrong)

        for fmt, w, h in ((0xA5, 64, 32), (0x85, 64, 32), (0x85, 16, 128), (0x85, 512, 256)):
            al = [[rnd.choice((0, 255)) for _ in range(w)] for _ in range(h)]
            data = bytearray(w * h * 4)
            for y in range(h):
                for x in range(w):
                    at = y * w + x
                    if fmt == 0x85:
                        at = k = i = 0
                        while 1 << i < max(w, h):
                            if 1 << i < w: at |= (x >> i & 1) << k; k += 1
                            if 1 << i < h: at |= (y >> i & 1) << k; k += 1
                            i += 1
                    data[at * 4] = al[y][x]
            out = [int(l) for l in go(struct.pack('<4I', fmt, w, h, 128) + bytes(data), 'a') if l]
            ow, oh = min(w, 256), min(h, 256)
            sx, sy = w // ow, h // oh
            want = [(sum(al[y * sy + j][x * sx + i] >= 128 for j in range(sy) for i in range(sx)) * 15 + sx * sy // 2) // (sx * sy) for y in range(oh) for x in range(ow)]
            print(f'{"ok  " if out == want else "FAIL"} ARGB {fmt:02X} {w}x{h}'); bad += out != want

        C = [[rnd.uniform(-3, 3) for _ in range(4)] for _ in range(512)]
        head = b''.join(struct.pack('<4f', *c) for c in C)
        v, c, r = (lambda s='xyzw', n=8, **k: src('v', n, s, **k)), (lambda n, s='xyzw', **k: src('c', n, s, **k)), (lambda n, s='xyzw', **k: src('r', n, s, **k))
        progs = {
            'move':         (ins(1, 'xy', v(), out=7, end=1), lambda a: (a[0], a[1])),
            'zw of a set':  (ins(1, 'xy', v('zwzw'), out=7, end=1), lambda a: (a[2], a[3])),
            'scale, shift': (ins(4, 'xy', v(), c(20), r(1), tmp=2) + ins(3, 'xy', r(2), c=c(21, 'zwzw'), out=7, end=1),
                             lambda a: (a[0] * C[20][0] + C[21][2], a[1] * C[20][1] + C[21][3])),
            'matrix':       (ins(7, 'x', v(), c(30), out=7) + ins(7, 'y', v(), c(31), out=7, end=1),
                             lambda a: tuple(sum(a[i] * C[30 + q][i] for i in range(4)) for q in (0, 1))),
            'negated':      (ins(2, 'xy', v('yxzw', neg=1), c(40, 'wzyx'), out=7, end=1), lambda a: (-a[1] * C[40][3], -a[0] * C[40][2])),
            'squared':      (ins(2, 'xy', v(), v(), out=7, end=1), None),
            'fraction':     (ins(14, 'xy', v(), out=7, end=1), None),
        }
        for name, (code, want) in progs.items():
            out = [l.split() for l in go(head + code, 'v', '0') if l]
            ok = out != [['none']] and all(int(l[0]) >= 0 for l in out)
            if want is None: good = not ok or int(out[0][0]) == -2
            else:
                good = ok and all(int(l[0]) == 8 for l in out)
                for _ in range(20 if good else 0):
                    at = [rnd.uniform(-2, 2) for _ in range(4)]
                    for l, w in zip(out, want(at)):
                        good &= abs(sum(float(x) * y for x, y in zip(l[1:], at + [1.0])) - w) < 1e-4
            print(f'{"ok  " if good else "FAIL"} {name}'); bad += not good
        branch = ins(1, 'xy', v(), out=7, sca=9) + ins(1, 'xy', v(), out=7, end=1)
        good = go(head + branch, 'v', '0')[0] == 'none'
        print(f'{"ok  " if good else "FAIL"} a branch is left alone'); bad += not good

        # A card turned to the eye, as GT5's trees are, and one whose cross product is the other way round
        def tree(flip):
            x, y = ('yzxw', 'zxyw') if not flip else ('zxyw', 'yzxw')
            p = ins(3, 'xyz', c(464), c=src('v', 9, 'xyzw', 1), tmp=0)
            p += ins(2, 'xyz', src('v', 4, y), r(0, x), tmp=1) + ins(4, 'xyz', src('v', 4, x), r(0, y), r(1, neg=1), tmp=0)
            p += ins(5, 'w', r(0), r(0), tmp=1) + ins(1, 'xyz', src('v', 4), tmp=2)
            d = struct.unpack('<4I', ins(0, '', c=r(1, 'wwww')))
            p += struct.pack('<4I', d[0], d[1] | (4 << 27), d[2], (d[3] & ~(63 << 7)) | (1 << 7) | (1 << 17))     # RSQ r1.w
            p += ins(2, 'xyz', r(1, 'wwww'), r(0), tmp=0)
            p += ins(2, 'xyz', r(0, 'zxyw'), src('v', 4, 'yzxw'), tmp=1) + ins(4, 'xyz', r(0, 'yzxw'), src('v', 4, 'zxyw'), r(1, neg=1), tmp=1)
            p += ins(2, 'xyz', src('v', 0, 'xxxx'), r(0), tmp=3) + ins(4, 'xyz', src('v', 0, 'yyyy'), r(2), r(3), tmp=3)
            p += ins(4, 'xyz', src('v', 0, 'zzzz'), r(1), r(3), tmp=3) + ins(3, 'xyz', src('v', 9), c=r(3), tmp=3) + ins(1, 'w', src('v', 0), tmp=3)
            for k in range(4): p += ins(7, 'xyzw'[k], r(3), c(k), out=0, end=k == 3)
            return p
        for name, code, want in (('a tree', tree(0), '1'), ('a tree turned the other way', tree(1), '0'), ('a plain mesh', ins(7, 'x', src('v', 0), c(0), out=0, end=1), '0')):
            good = go(head + code, 'c')[0] == want
            print(f'{"ok  " if good else "FAIL"} card: {name}'); bad += not good
    print('failed' if bad else 'all ok'); return bool(bad)

if __name__ == '__main__':
    sys.exit(main())
