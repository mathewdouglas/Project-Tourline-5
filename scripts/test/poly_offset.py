"""Offline test of the polygon offset in the pipeline key (RSX_POLY_OFFSET; d3d12/draw_keys.inc in the runtime).

    .venv\\Scripts\\python scripts/test/poly_offset.py

Packs offsets into the upper bits of a cull key and reads them back; the game's own values are among them.
"""
import os, pathlib, re, subprocess, sys, tempfile
ROOT = pathlib.Path(__file__).resolve().parents[2]
RT = pathlib.Path(os.environ.get("PS3RECOMP_DIR") or ROOT.parent / "ps3recomp-tourline5")
clang = next((p for p in (r"C:\Program Files\LLVM\bin\clang.exe", "clang") if p == "clang" or os.path.exists(p)))
text = (RT / "libs/video/d3d12/draw_keys.inc").read_text(encoding="utf-8")
part = re.search(r"#define POFS_BIAS_MAX.*?\nstatic float pofs_shift[^\n]*\n", text, re.S)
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
    u32 k = pofs_pack(1.0f, 0.01f);
    ok(pofs_factor_of(k) == 1.0f && pofs_bias_of(k) == 0 && pofs_shift(0.01f) == 0.0f, "the shadow maps' offset (1, 0.01) is a slope factor of 1 alone, as disc_race.inc builds it before a race");
    k = pofs_pack(-2.0f, -2.0f);
    ok(pofs_factor_of(k) == -2.0f && pofs_bias_of(k) == -2 && pofs_shift(-2.0f) == 0.0f, "-2, -2 is all in the pipeline");
    ok(pofs_pack(-1.0f, -13308.5f) == pofs_pack(-1.0f, 0.0f) && fabsf(pofs_shift(-13308.5f) * 16777216.0f + 13308.5f) < 0.01f, "-1, -13308.5: the bias is not in the key");
    ok(!pofs_pack(0.0f, 0.0f) && !pofs_pack(0.01f, -0.4f) && !pofs_pack(0.0f, 5000.0f), "nothing for the pipeline: no key bits");
    ok(pofs_bias_of(5u) == 0 && pofs_factor_of(5u) == 0.0f, "a key without an offset has none");
    ok(pofs_bias_of(0xEF000005u) == 0 && pofs_factor_of(0xEF000005u) == 0.0f, "nor has one with a stencil write mask (bits 24 to 31)");
    ok(!pofs_pack(NAN, NAN) && pofs_shift(NAN) == 0.0f && pofs_shift(INFINITY) == 0.0f, "not a number: nothing");
    ok(pofs_factor_of(pofs_pack(1000.0f, 0.0f)) == 127.0f / 8 && pofs_factor_of(pofs_pack(-1000.0f, 0.0f)) == -127.0f / 8, "factor clamped");
    int wrong = 0, low = 0; u32 seen[64]; int n = 0;
    for (int i = -2000000; i <= 2000000; i++) {
        const float b = (float)i / 100.0f; const u32 q = pofs_pack(-1.0f, b);
        const double all = pofs_bias_of(q) + (double)pofs_shift(b) * 16777216.0;
        if (fabs(all - b) >= 1.0 + fabs(b) * 1e-5) wrong++;
        if (q & 0xFFu) low++;
        int j = 0; while (j < n && seen[j] != q) j++;
        if (j == n && n < 64) seen[n++] = q;
    }
    ok(!wrong, "pipeline and shift together are the bias, to a step of the depth buffer"); ok(!low, "the cull bits stay free");
    ok(n == 5, "a bias that changes all the time asks for 5 pipelines at most");
    puts(bad ? "poly_offset: FAILED" : "poly_offset: ok");
    return bad != 0;
}
"""
with tempfile.TemporaryDirectory() as d:
    c, exe = os.path.join(d, "t.c"), os.path.join(d, "t.exe")
    pathlib.Path(c).write_text(SRC, encoding="utf-8")
    subprocess.run([clang, "-O2", "-Wall", c, "-o", exe], check=True)
    sys.exit(subprocess.run([exe]).returncode)
