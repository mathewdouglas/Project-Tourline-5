"""Offline test of the polygon offset in the pipeline key (RSX_POLY_OFFSET; d3d12/draw_keys.inc in the runtime).

    .venv\\Scripts\\python scripts/test/poly_offset.py

Packs offsets into the upper bits of a cull key and reads them back; the game's own values are among them.
"""
import os, pathlib, re, subprocess, sys, tempfile
ROOT = pathlib.Path(__file__).resolve().parents[2]
RT = pathlib.Path(os.environ.get("PS3RECOMP_DIR") or ROOT.parent / "ps3recomp-tourline5")
clang = next((p for p in (r"C:\Program Files\LLVM\bin\clang.exe", "clang") if p == "clang" or os.path.exists(p)))
text = (RT / "libs/video/d3d12/draw_keys.inc").read_text(encoding="utf-8")
part = re.search(r"static u32 pofs_pack\(.*?\nstatic inline int pofs_bias_of[^\n]*\n", text, re.S)
if not part:
    sys.exit("FAIL: pofs_pack is not in d3d12/draw_keys.inc")
SRC = r"""
#include <math.h>
#include <stdio.h>
#include <stdint.h>
typedef uint32_t u32;
""" + part[0] + r"""
static int bad;
static void ok(int c, const char* what) { if (!c) { bad++; printf("FAIL: %s\n", what); } }
int main(void)
{
    u32 k = pofs_pack(1.0f, 0.01f, 10);
    ok(k == 8u << 8, "the shadow maps' offset (1, 0.01) is a slope factor of 1 and no bias: what disc_race.inc builds before a race");
    ok(pofs_factor_of(k) == 1.0f && pofs_bias_of(k) == 0, "and reads back so");
    k = pofs_pack(-2.0f, -2.0f, 10);
    ok(pofs_factor_of(k) == -2.0f && pofs_bias_of(k) == -2, "-2, -2");
    k = pofs_pack(-1.0f, -13308.5f, 10);
    ok(pofs_factor_of(k) == -1.0f && pofs_bias_of(k) <= -13300 && pofs_bias_of(k) >= -13320, "-1, -13308.5 within 0.1%");
    ok(!pofs_pack(0.0f, 0.0f, 10) && !pofs_pack(0.01f, -0.4f, 10), "nothing to apply: no key bits");
    ok(!pofs_pack(NAN, 1.0f, 10) && !pofs_pack(1.0f, INFINITY, 10), "not a number: no key bits");
    ok(pofs_factor_of(pofs_pack(1000.0f, 0.0f, 10)) == 127.0f / 8 && pofs_factor_of(pofs_pack(-1000.0f, 0.0f, 10)) == -127.0f / 8, "factor clamped");
    ok(pofs_bias_of(pofs_pack(0.0f, 9.0e8f, 10)) >= 8388607, "bias clamped to half the depth range, sign kept");
    int far = 0, low = 0, two = 0;
    for (int b = -8000000; b <= 8000000; b += 37) {
        const u32 q = pofs_pack(-1.0f, (float)b, 10), r = pofs_pack(-1.0f, (float)b, 1);
        const int v = pofs_bias_of(q), w = pofs_bias_of(r) < 0 ? -pofs_bias_of(r) : pofs_bias_of(r);
        if (fabs((double)v - b) > fabs((double)b) * 0.002 + 0.5) far++;
        if ((q | r) & 0xFFu) low++;
        if (w & (w - 1)) two++;
    }
    ok(!far, "a bias is kept within 0.2%"); ok(!low, "the cull bits stay free"); ok(!two, "the coarse form is a power of two");
    puts(bad ? "poly_offset: FAILED" : "poly_offset: ok");
    return bad != 0;
}
"""
with tempfile.TemporaryDirectory() as d:
    c, exe = os.path.join(d, "t.c"), os.path.join(d, "t.exe")
    pathlib.Path(c).write_text(SRC, encoding="utf-8")
    subprocess.run([clang, "-O2", "-Wall", c, "-o", exe], check=True)
    sys.exit(subprocess.run([exe]).returncode)
