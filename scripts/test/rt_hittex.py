"""Offline test of rsx_rt_hittex.h (RSX_RT_HIT_TEX): the textures the rays see where they hit.

  python scripts/test/rt_hittex.py [--runtime scratch/runtime]

 - DXT1/3/5 textures of several sizes: every level of the slice, read back, against a plain decoder written here
   and against the texture's own smaller levels.
 - A texture without smaller levels, and A8R8G8B8 in both orders: the slice is close to the picture and to its means.
 - Sizes that are not powers of two, pictures of slopes: refused.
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
typedef long long LONGLONG;
typedef struct ID3D12Resource ID3D12Resource;
#define RTK_NO_GPU
static u8* vm_base;
static int rtm_alpha_on(void) { return 1; }
static int rt_env_int(const char* n, int d) { (void)n; return d; }
u32 rsx_log2_ceil(u32 v) { u32 l = 0; while ((1u << l) < v) l++; return l; }
u32 rsx_swizzle_offset(u32 x, u32 y, u32 lw, u32 lh)
{
    u32 off = 0, s = 0;
    while (lw && lh) { off |= (x & 1u) << s++; x >>= 1; off |= (y & 1u) << s++; y >>= 1; lw--; lh--; }
    return off | ((x | y) << s);
}
#include "rsx_rt_hittex.h"
int main(int argc, char** argv)
{
    FILE* f = fopen(argv[1], "rb");
    static u8 b[1 << 25], out[HTX_TIGHT + 64];
    fread(b, 1, sizeof b, f); fclose(f);
    vm_base = b;
    HtxTex t = {0};
    t.off = 16; t.fmt = strtoul(argv[3], 0, 0); t.w = atoi(argv[4]); t.h = atoi(argv[5]); t.mips = atoi(argv[6]);
    const int r = htx_on() ? htx_make(&t, out) : -2;
    f = fopen(argv[2], "wb"); fwrite(out, 1, HTX_TIGHT, f); fclose(f);
    printf("%d %u\n", r, htx_level_at(HTX_LEVELS));
    return 0;
}
'''

def c565(c): return ((c >> 11 << 3) | (c >> 13), (c >> 5 & 63) << 2 | (c >> 9 & 3), (c & 31) << 3 | (c >> 2 & 7))
def colours(b, four):
    c0, c1, idx = struct.unpack('<HHI', b)
    a, z = c565(c0), c565(c1)
    if c0 > c1 or four: p = [a, z, tuple((2 * x + y) / 3 for x, y in zip(a, z)), tuple((x + 2 * y) / 3 for x, y in zip(a, z))]
    else: p = [a, z, tuple((x + y) / 2 for x, y in zip(a, z)), None]
    return [p[idx >> (2 * t) & 3] for t in range(16)]
def image(data, w, h, bs, four):
    im = [[None] * w for _ in range(h)]
    bw = max(1, (w + 3) // 4)
    for y in range(max(1, (h + 3) // 4)):
        for x in range(bw):
            o = (y * bw + x) * bs
            for i, c in enumerate(colours(data[o + bs - 8:o + bs], four)):
                if y * 4 + i // 4 < h and x * 4 + i % 4 < w: im[y * 4 + i // 4][x * 4 + i % 4] = c
    return im
def diff(a, b):
    n = s = m = 0
    for ra, rb in zip(a, b):
        for p, q in zip(ra, rb):
            if p is None or q is None: m = max(m, 0 if p is q else 999); continue
            d = max(abs(x - y) for x, y in zip(p, q)); n += 1; s += d; m = max(m, d)
    return s / max(n, 1), m
def half(im):
    h, w = len(im) // 2, len(im[0]) // 2
    return [[tuple(sum(im[2 * y + j][2 * x + i][k] for j in (0, 1) for i in (0, 1)) / 4 for k in range(3)) for x in range(w)] for y in range(h)]
def swz(x, y, w, h):
    o = s = 0
    while w > 1 and h > 1: o |= (x & 1) << s | (y & 1) << (s + 1); s += 2; x >>= 1; y >>= 1; w >>= 1; h >>= 1
    return o | (x | y) << s

def main():
    ap = argparse.ArgumentParser(); ap.add_argument('--runtime', default=os.environ.get('PS3RECOMP_DIR') or 'scratch/runtime')
    a = ap.parse_args()
    cc = shutil.which('clang') or r'C:\Program Files\LLVM\bin\clang.exe'
    rnd, bad = random.Random(5), 0
    with tempfile.TemporaryDirectory() as t:
        t = Path(t); (t / 'h.c').write_text(HARNESS)
        subprocess.run([cc, '-O1', '-w', '-I', str(Path(a.runtime) / 'libs/video'), str(t / 'h.c'), '-o', str(t / 'h.exe')], check=True)
        def go(data, fmt, w, h, mips):
            (t / 'i').write_bytes(bytes(16) + data)
            r = subprocess.run([str(t / 'h.exe'), str(t / 'i'), str(t / 'o'), hex(fmt), str(w), str(h), str(mips)], capture_output=True, text=True, check=True).stdout.split()
            d, lv, o = (t / 'o').read_bytes(), [], 0
            for l in range(9):
                n = 256 >> l; k = max(1, (n + 3) // 4) ** 2 * 8
                lv.append((n, d[o:o + k])); o += k
            return int(r[0]), int(r[1]), lv
        def say(ok, what):
            nonlocal bad
            print(('ok   ' if ok else 'FAIL ') + what); bad += not ok
        for fmt, bs in ((0x86, 8), (0x87, 16), (0x88, 16)):
            for w, h in ((256, 256), (64, 64), (128, 32), (512, 256), (1024, 1024), (8, 8)):
                chain, sizes, mw, mh = b'', [], w, h
                while mw >= 4 and mh >= 4:
                    n = (mw // 4) * (mh // 4) * bs
                    sizes.append((mw, mh, len(chain), n)); chain += rnd.randbytes(n); mw //= 2; mh //= 2
                r, size, lv = go(chain, fmt, w, h, 12)
                first = next(i for i, s in enumerate(sizes) if s[0] <= 256 and s[1] <= 256)
                kw, kh = sizes[first][:2]
                ok = r == (kw.bit_length() - 1 | (kh.bit_length() - 1) << 4) and size <= 51200
                worst = 0
                for l, (sw, sh, o, n) in enumerate(sizes[first:]):
                    src, got = image(chain[o:o + n], sw, sh, bs, bs == 16), image(lv[l][1], lv[l][0], lv[l][0], 8, False)
                    want = [[src[y % sh][x % sw] for x in range(lv[l][0])] for y in range(lv[l][0])]
                    worst = max(worst, diff(want, got)[1])
                say(ok and worst < 1e-6, f'{fmt:02X} {w}x{h}: kept at {kw}x{kh}, its own levels are exact (off by {worst:g})')
        # no smaller levels of its own: made here from smooth pictures
        import math
        # (one colour axis a block, as compressed textures can hold: red falls where green rises)
        def px(x, y, w, h):
            v = math.sin(6.2832 * x / w) * math.cos(6.2832 * y / h)
            return int(120 - 60 * v), int(127 + 100 * v), int(90 + 40 * v)
        for fmt in (0x85, 0xA5):
            for w, h in ((256, 256), (64, 128), (512, 512)):
                buf = bytearray(w * h * 4)
                for y in range(h):
                    for x in range(w):
                        o = (y * w + x if fmt & 0x20 else swz(x, y, w, h)) * 4
                        buf[o:o + 4] = bytes((255,) + px(x, y, w, h))
                r, _, lv = go(bytes(buf), fmt, w, h, 1)
                f = max(w, h) // 256 or 1
                kw, kh = w // f, h // f
                im = [[px(x * f + f // 2, y * f + f // 2, w, h) for x in range(kw)] for y in range(kh)]
                full = [[im[y % kh][x % kw] for x in range(256)] for y in range(256)]
                res = []
                for n, d in lv[:5]:
                    res.append(diff(full, image(d, n, n, 8, False))[0]); full = half(full)
                mean = [sum(p[k] for row in im for p in row) / (kw * kh) for k in range(3)]
                last = image(lv[8][1], 1, 1, 8, False)[0][0]
                say(max(abs(x - y) for x, y in zip(mean, last)) < 9, f'{fmt:02X} {w}x{h}: the smallest level is the mean colour')
                say(r >= 0 and max(res) < 12, f'{fmt:02X} {w}x{h}: mean error by level ' + ' '.join(f'{x:.1f}' for x in res))
        say(go(bytes(1 << 16), 0x86, 96, 64, 1)[0] == -1, '96x64 is refused')
        say(go(struct.pack('<HHI', 0x841F, 0x841F, 0) * 1024, 0x86, 64, 64, 1)[0] == -1, 'a picture of slopes is refused')
        say(go(rnd.randbytes(1 << 17), 0x86, 512, 512, 1)[0] == -1, '512x512 without smaller levels is refused')
    print('failed' if bad else 'all ok'); return bool(bad)

if __name__ == '__main__':
    sys.exit(main())
