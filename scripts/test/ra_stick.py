"""ra_stick.py: offline check of the right stick working GT5's adjustments menu (RA).

Builds the decision in the runtime's pad_ra_stick.h and the repeat in src/gt5p_ra.cpp on their own and walks them
through a race: looking around, the menu opening and closing with the stick held over, choosing, holding.

  python scripts/test/ra_stick.py [clang++]
"""
import os
import pathlib
import re
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
RT = pathlib.Path(os.environ.get("PS3RECOMP_DIR") or ROOT / "scratch/runtime")
CC = sys.argv[1] if len(sys.argv) > 1 else r"C:\Program Files\LLVM\bin\clang++.exe"
part = re.search(r"/\* \[ra-repeat\].*?/\* \[/ra-repeat\] \*/",
                 (ROOT / "src/gt5p_ra.cpp").read_text(encoding="utf-8"), re.S).group(0)
TEST = r"""
#include <cstdint>
#include <cstdio>
#include "pad_ra_stick.h"
%s
static int bad;
#define CHECK(c) do { if (!(c)) { bad++; printf("line %%d: %%s\n", __LINE__, #c); } } while (0)
int main() {
    const int M = 128, L = 0, H = 255;
    { /* the option off, or a race the port knows no menu of: as before */
        pad_ra_state s = {}; pad_ra_out o = pad_ra_step(&s, 0, 1, 1, 1, H, M);
        CHECK(!o.dpad && !o.rest && !o.dir);
        o = pad_ra_step(&s, 1, 0, 0, 1, H, M); CHECK(o.dpad && !o.rest && !o.dir);
        o = pad_ra_step(&s, 1, 0, 0, 0, H, M); CHECK(o.dpad && !o.rest); }
    { /* no looking around: the D-Pad while the menu is closed */
        pad_ra_state s = {}; pad_ra_out o = pad_ra_step(&s, 1, 1, 0, 0, H, M);
        CHECK(o.dpad && !o.rest && !o.dir);
        o = pad_ra_step(&s, 1, 1, 1, 0, H, M);  CHECK(!o.dpad && o.rest && !o.dir);   /* it opened by that push */
        o = pad_ra_step(&s, 1, 1, 1, 0, M, M);  CHECK(!o.dpad && o.rest && !o.dir);
        o = pad_ra_step(&s, 1, 1, 1, 0, H, M);  CHECK(!o.dpad && o.rest && o.dir == 2); }
    { /* looking around */
        pad_ra_state s = {}; pad_ra_out o;
        o = pad_ra_step(&s, 1, 1, 0, 1, H, M);  CHECK(!o.dpad && !o.rest && !o.dir);  /* the view's */
        o = pad_ra_step(&s, 1, 1, 1, 1, H, M);  CHECK(o.rest && !o.dir);              /* opened while looking right */
        o = pad_ra_step(&s, 1, 1, 1, 1, 150, 120); CHECK(o.rest && !o.dir);
        o = pad_ra_step(&s, 1, 1, 1, 1, L, M);  CHECK(o.rest && o.dir == 1);
        o = pad_ra_step(&s, 1, 1, 1, 1, H, 200); CHECK(o.dir == 2);
        o = pad_ra_step(&s, 1, 1, 1, 1, 100, L); CHECK(o.dir == 3);
        o = pad_ra_step(&s, 1, 1, 1, 1, 160, H); CHECK(o.dir == 4);
        o = pad_ra_step(&s, 1, 1, 0, 1, 160, H); CHECK(o.rest && !o.dir && !o.dpad);  /* closed, still held down */
        o = pad_ra_step(&s, 1, 1, 0, 1, M, M);  CHECK(!o.rest);
        o = pad_ra_step(&s, 1, 1, 0, 1, M, H);  CHECK(!o.rest && !o.dir && !o.dpad);  /* the view's again */
        o = pad_ra_step(&s, 1, 0, 1, 1, M, H);  CHECK(o.dpad && !o.rest); }           /* the race is over */
    { /* one press at once, then again and again */
        Repeat r; int n = 0;
        CHECK(!r.step(0, 1000)); CHECK(r.step(2, 1016));
        for (uint64_t t = 1032; t < 1016 + 400; t += 16) n += r.step(2, t);
        CHECK(n == 0);
        for (uint64_t t = 1424; t < 2424; t += 16) n += r.step(2, t);
        CHECK(n >= 6 && n <= 9);
        CHECK(r.step(1, 2430)); CHECK(!r.step(0, 2446)); CHECK(r.step(1, 2462)); }
    printf(bad ? "FAILED\n" : "ra_stick: PASS\n");
    return bad != 0;
}
""" % part
with tempfile.TemporaryDirectory() as td:
    td = pathlib.Path(td)
    (td / "t.cpp").write_text(TEST, encoding="utf-8")
    subprocess.run([CC, "-std=c++17", "-Wall", "-I", str(RT / "libs/input"), "-o", str(td / "t.exe"), str(td / "t.cpp")], check=True)
    sys.exit(subprocess.run([str(td / "t.exe")]).returncode)
