"""Test when ray tracing makes the game draw less (src/gt5p_rt_save.cpp) without the game.

    .venv\Scripts\python scripts\test\rt_save.py
"""
import os
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]

HARNESS = r"""
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "gt5p_lod.h"
#include "gt5p_reflect.h"
double g_test_now = 0;
extern "C" { volatile long g_rsx_rt_takes = 0; static int race = 1; int gt5p_patches_in_race(void) { return race; }
             void gt5p_rt_save_frame(void); }
static bool simple; static int faces = 6, changes;
void gt5p_lod_rt_shadow(bool s) { simple = s; changes++; }
void gt5p_reflect_rt_faces(int f) { faces = f; changes++; }
static int bad;
#define CHECK(c, what) do { bool ok_ = (c); printf("%s %s\n", ok_ ? "PASS" : "FAIL", what); if (!ok_) bad++; } while (0)
static void run(int n, int bits) {     /* bits < 0: pictures without a traced frame */
    for (int i = 0; i < n; i++) {
        if (bits >= 0) g_rsx_rt_takes = ((g_rsx_rt_takes & ~3l) + 4) | bits;
        g_test_now += 1.0 / 60; gt5p_rt_save_frame();
    }
}
int main(int, char** v) {
    if (!strcmp(v[1], "0")) { run(300, 3); CHECK(!simple && faces == 6 && !changes, "=0: nothing is ever left out"); return bad; }
    if (!strcmp(v[1], "3")) {
        run(70, 3); int on = 0, off = 0; for (int i = 0; i < 1200; i++) { run(1, 3); (simple ? on : off)++; }
        CHECK(on > 500 && off > 500, "=3: takes turns"); return bad;
    }
    run(300, -1); CHECK(!changes, "no ray tracing: the game's own");
    run(50, 3);   CHECK(!simple && faces == 6, "not before a second of traced frames");
    run(20, 3);   CHECK(simple && faces == 2, "sun and reflections traced: both");
    run(5, -1);   CHECK(simple && faces == 2, "a few pictures without a traced frame change nothing");
    run(1, 0);    CHECK(!simple && faces == 6, "a frame that is not traced: all back at once");
    run(80, 1);   CHECK(simple && faces == 6, "only the sun (RT Shadows): only the shadow map");
    run(1, 3);    CHECK(simple && faces == 6, "reflections have to last a second too");
    run(80, 3);   CHECK(simple && faces == 2, "then both");
    run(20, -1);  CHECK(!simple && faces == 6, "tracing stops: all back");
    run(80, 3); race = 0; run(1, 3); CHECK(!simple && faces == 6, "outside a race: all back");
    race = 1; changes = 0; run(600, 3); CHECK(changes == 2, "steady: set once");
    return bad;
}
"""


def main() -> int:
    clang = os.environ.get("CLANGXX") or r"C:\Program Files\LLVM\bin\clang++.exe"
    with tempfile.TemporaryDirectory() as td:
        src, exe = Path(td) / "t.cpp", Path(td) / "t.exe"
        src.write_text(HARNESS)
        subprocess.run([clang, "-std=c++17", "-O1", "-DGT5P_RT_SAVE_TEST", "-I", str(ROOT / "src"), str(src),
                        str(ROOT / "src/gt5p_rt_save.cpp"), "-o", str(exe)], check=True)
        bad = 0
        for mode in ("1", "0", "3"):
            r = subprocess.run([str(exe), mode], env={**os.environ, "GT5P_RT_SAVE": mode}, stderr=subprocess.DEVNULL)
            bad += r.returncode
    print("rt_save:", "FAIL" if bad else "PASS")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
