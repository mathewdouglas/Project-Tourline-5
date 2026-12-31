"""The texture formats RSX_TEX_ALL_FORMATS lets through (#142, point 1), and RSX_REMAP_ALL_ZERO (point 4).

A format has to be known in three places: the bind (callbacks.inc), the upload (replay.inc) and the
decoder with its channel order (rsx_texture_layout.c). Up to 0.8.13 the first two left out the packed
16-bit colours, X16, Y16_X16 and the float ones, and the unit kept the texture of the draw before.

    python scripts/test/tex_formats.py          (PS3RECOMP_DIR names the runtime)
"""
import os, re, shutil, subprocess, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
VIDEO = Path(os.environ.get('PS3RECOMP_DIR') or ROOT.parent / 'ps3recomp-tourline5') / 'libs' / 'video'

C = r'''
#include <stdio.h>
#include "rsx_texture_layout.h"
static int bad;
static void order(const char* what, u32 fmt, u32 ctl, int a, int r, int g, int b)
{
    u8 o[4]; rsx_texture_component_remap(ctl, fmt, o);
    const int ok = o[0] == a && o[1] == r && o[2] == g && o[3] == b;
    printf("%s %s: %u %u %u %u\n", ok ? "ok  " : "BAD ", what, o[0], o[1], o[2], o[3]); bad += !ok;
}
static void texel(const char* what, u32 fmt, const u8* src, const u8* want, u32 n)
{
    rsx_tex_layout tl; u8 d[256] = {0};
    rsx_texture_layout_pitched(fmt | 0x20u, 1, 1, 0, &tl);
    rsx_texture_decode_rows(d, 256, src, 1, 1, &tl, 0, 0, 1);
    int ok = 1; for (u32 i = 0; i < n; i++) ok &= d[i] == want[i];
    printf("%s %s: %02X %02X %02X %02X\n", ok ? "ok  " : "BAD ", what, d[0], d[1], d[2], d[3]); bad += !ok;
}
int main(void)
{
    enum { Z = RSX_REMAP_ZERO, O = RSX_REMAP_ONE };
    order("A8R8G8B8, as it is", 0x85, 0xAAE4, 3, 0, 1, 2);
    order("X16, as it is",      0x94, 0xAAE4, 0, O, 0, O);
    order("X16, the lamps' own: alpha from green, no colour", 0x94, 0x02EE, 0, Z, Z, Z);
    order("Y16_X16",            0x95, 0xAAE4, 0, 1, 0, 1);
    order("Y16_X16 float",      0x9F, 0xAAE4, 0, 1, 0, 1);
    order("X32 float",          0x9C, 0xAAE4, 0, 0, 0, 0);
    order("never set: as it is",            0x85, 0, 3, 0, 1, 2);
    order("0 written: all zero",            0x85, rsx_control1_written(0), Z, Z, Z, Z);
    order("another value stays as written", 0x85, rsx_control1_written(0xAA1B), 2, 1, 0, 3);
    { const int c = rsx_control1_const(0) == 0 && rsx_control1_const(rsx_control1_written(0)) && rsx_control1_const(0x5500) && !rsx_control1_const(0xAAE4) && !rsx_control1_const(0x0200);
      printf("%s which ones are constants\n", c ? "ok  " : "BAD "); bad += !c; }
    { const u8 s[2] = {0x12, 0x34}, w[2] = {0x34, 0x12}; texel("X16 is big-endian", 0x94, s, w, 2); }
    { const u8 s[4] = {0x00, 0x11, 0x22, 0x33}, w[4] = {0x11, 0x22, 0x33, 0xFF}; texel("D8R8G8B8 is opaque", 0x9E, s, w, 4); }
    return bad != 0;
}
'''


def main():
    bad = 0
    text = {n: (VIDEO / 'd3d12' / n).read_text('utf8') for n in ('targets.inc', 'callbacks.inc', 'replay.inc')}
    body = re.search(r'static int tex_more_format\(u32 bf\)\n\{.*?\n\}', text['targets.inc'], re.S)
    want = {0x82, 0x83, 0x84, 0x94, 0x95, 0x97, 0x9C, 0x9D, 0x9E, 0x9F}
    have = {int(x, 16) for x in re.findall(r'bf == (0x[0-9A-F]+)', body.group(0))} if body else set()
    for ok, what in ((have == want, 'the ten formats are in tex_more_format'),
                     ('tex_more_format(base_fmt) /*' in text['callbacks.inc'], 'the bind asks it'),
                     ('tex_more_format(_bf)' in text['replay.inc'], 'the upload asks it')):
        print('ok  ' if ok else 'BAD ', what); bad |= not ok
    cc = shutil.which('clang-cl') or r'C:\Program Files\LLVM\bin\clang-cl.exe'
    with tempfile.TemporaryDirectory(prefix='texfmt_') as d:
        d = Path(d); (d / 't.c').write_text(C, encoding='utf8')
        r = subprocess.run([cc, '/nologo', '/O1', '/W0', f'/I{VIDEO}', f'/I{VIDEO.parents[1] / "include"}', 't.c',
                            str(VIDEO / 'rsx_texture_layout.c'), '/Fe:t.exe'], cwd=d, capture_output=True, text=True)
        if r.returncode:
            print(r.stdout[-2000:], r.stderr[-2000:]); return 1
        r = subprocess.run([str(d / 't.exe')], capture_output=True, text=True)
        print(r.stdout, end=''); bad |= r.returncode != 0
    print('FAILED' if bad else 'all right')
    return int(bool(bad))


if __name__ == '__main__':
    sys.exit(main())
