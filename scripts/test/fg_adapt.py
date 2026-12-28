"""Frame Generation that follows the game's speed (RSX_FG_ADAPT, rsx_fg_fit.h).

Compiles the real header and plays a game against it: `native` FPS without generation, a share of that with it, and
vsync holding shown frames at the display's rate.
"""
import os
import shutil
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
RUNTIME = Path(os.environ.get("PS3RECOMP_DIR", ROOT.parent / "ps3recomp-tourline5"))
SRC = r'''
#include <stdio.h>
#include <stdlib.h>
#include "rsx_fg_fit.h"
/* hz base want cost, then native FPS per 10 s; prints the frames made at the end of each and how often it switched */
int main(int argc, char** argv)
{
    FgFit f = {0}; double hz = atof(argv[1]); unsigned base = atoi(argv[2]), want = atoi(argv[3]), k = base; double cost = atof(argv[4]);
    for (int i = 5; i < argc; i++) {
        double t = 0; int sw = 0, n = 0;
        while (t < 10000) {
            double fps = atof(argv[i]); if (k > base) fps *= cost;
            if (fps * (k + 1) > hz) fps = hz / (k + 1);
            double dt = 1000.0 / fps; if (++n % 97 == 0) dt += 30;      /* a hitch now and then */
            t += dt; unsigned was = k; k = fg_fit_step(&f, base, want, hz, dt); sw += k != was;
        }
        printf("%u/%d ", k, sw);
    }
    return 0;
}
'''


def main():
    cc = shutil.which("clang") or r"C:\Program Files\LLVM\bin\clang.exe"
    work = Path(tempfile.mkdtemp(prefix="fg-adapt-", dir=ROOT / "scratch"))
    try:
        (work / "t.c").write_text(SRC, encoding="utf-8")
        subprocess.run([cc, "-D_CRT_SECURE_NO_WARNINGS", "-I", str(RUNTIME / "libs/video"), str(work / "t.c"), "-o", str(work / "t.exe")], check=True)

        def run(*a):
            out = subprocess.run([str(work / "t.exe"), *map(str, a)], capture_output=True, text=True, check=True).stdout.split()
            return [tuple(map(int, x.split("/"))) for x in out]
        # 100 Hz, 2x: on at 48 and 40, off at 59, on again at 45
        r = run(100, 0, 1, 0.9, 59, 48, 40, 59, 45)
        assert [k for k, _ in r] == [0, 1, 1, 0, 1] and all(s <= 1 for _, s in r), r
        # near the limit it may try, but not all the time
        r = run(100, 0, 1, 0.97, *[49.3] * 6, *[52] * 3)
        assert sum(s for _, s in r) <= 8, r
        # 144 Hz, 3x wanted: 2x at 60, 3x when the game drops to 40
        r = run(144, 1, 2, 0.95, 60, 40, 60)
        assert [k for k, _ in r] == [1, 2, 1], r
        # 120 Hz: 2x always
        assert all(k == 1 and s == 0 for k, s in run(120, 1, 1, 0.9, 59.9, 30, 59.9))
        # 60 Hz: only below 30
        assert [k for k, _ in run(60, 0, 1, 0.9, 59.9, 40, 25)] == [0, 0, 1]
    finally:
        shutil.rmtree(work, ignore_errors=True)
    print("fg_adapt: ok")


if __name__ == "__main__":
    main()
