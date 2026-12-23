"""Which small pictures are drawn larger, and by how much (libs/video/rsx_target_scale.h), on made-up frames.

    python scripts/test/target_scale.py [--runtime DIR]
"""
import argparse, os, pathlib, shutil, subprocess, sys, tempfile

REPO = pathlib.Path(__file__).resolve().parents[2]
HARNESS = r"""
#include <stdio.h>
#include "libs/video/rsx_target_scale.h"
static int bad;
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); bad++; } } while (0)
enum { C = 0x1980000, D = 0x1A80000, SCENE = 0x1100000, Z = 0x2880000 };
static TsPass P(uint32_t rt, uint32_t z, uint32_t w, uint32_t h) { TsPass p = { rt, z, w, h, 0x128, 4 * w }; return p; }
static void cloud(TsState* s, uint32_t w, uint32_t h) {     /* the scene, the depth copy, a clear, the puffs, the stretch */
    TsPass a = { SCENE, Z, 1280, 1080, 0x128, 5120 }, d = P(D, 0, w, h), k = P(C, 0, w, h), c = P(C, D, w, h);
    ts_note(s, &a, 1); ts_note(s, &d, 0); ts_note(s, &k, 0); ts_note(s, &c, 1); ts_note(s, &c, 1); ts_note(s, &a, 1);
}
int main(void) {
    /* the scale */
    const uint32_t hd[4] = { 1080, 1080, 1080, 1080 }, q[4] = { 1080, 1080, 1080, 720 }, k4[4] = { 2160, 1080, 2160, 1440 }, sd[4] = { 720, 720, 720, 720 };
    CHECK(ts_smoke_scale8(1080, 0, 0, hd, 4) == 23);           /* 1035 rows: never the window's 1080 */
    CHECK(ts_smoke_scale8(720, 0, 0, q, 4) == 15);
    CHECK(ts_smoke_scale8(1440, 0, 0, k4, 4) == 31);
    CHECK(ts_smoke_scale8(2160, 0, 0, k4, 4) == 31);
    CHECK(ts_smoke_scale8(720, 1, 0, sd, 4) == 12);            /* a handheld at 720p: 960x540 */
    CHECK(ts_smoke_scale8(2160, 1, 0, 0, 0) == 16);
    CHECK(ts_smoke_scale8(1080, 0, 1, hd, 4) == 8);
    CHECK(ts_smoke_scale8(1080, 0, 2, hd, 4) == 16);
    CHECK(ts_smoke_scale8(360, 0, 0, 0, 0) == 8 && ts_smoke_scale8(240, 0, 0, 0, 0) == 8 && ts_smoke_scale8(0, 0, 0, 0, 0) == 8);
    for (uint32_t lines = 200; lines < 5000; lines += 7) for (int sh = 0; sh < 2; sh++) for (int ch = 0; ch < 5; ch++) {
        const uint32_t av[2] = { lines, 1080 }, f = ts_smoke_scale8(lines, sh, ch, av, 2);
        CHECK(f >= 8 && f <= 32);
        if (f > 8) for (int i = 0; i < 2; i++) CHECK(360 * f / 8 != av[i] && 288 * f / 8 != av[i] && 216 * f / 8 != av[i]);
    }
    /* smoke, large in its first frame; the memory's other uses are not */
    static TsState s; TsEnt* e;
    ts_frame(&s, 1, 23, 16); CHECK(!ts_find(&s, C, 640, 360));
    cloud(&s, 640, 360);
    e = ts_find(&s, C, 640, 360); CHECK(e && e->f8 == 23); CHECK(ts_find(&s, D, 640, 360) == e); CHECK(!ts_find(&s, SCENE, 640, 360));
    CHECK(!ts_find(&s, C, 800, 452));
    ts_frame(&s, 2, 23, 16); CHECK(!ts_find(&s, C, 384, 216));                      /* a frame without a cloud */
    CHECK(ts_held(&s, C, 23, 640, 360) == e); CHECK(!ts_held(&s, C, 16, 640, 360)); /* its clear in a batch of its own */
    ts_frame(&s, 9, 23, 16); CHECK(!ts_held(&s, C, 23, 640, 360));
    /* a thinner size in the same memory uses the same target */
    cloud(&s, 512, 288); e = ts_find(&s, C, 512, 288); CHECK(e && e->w == 512);
    CHECK(ts_fits(e, 23, 640 * 23 / 8, 360 * 23 / 8)); CHECK(!ts_fits(e, 0, 1920, 1080)); CHECK(!ts_fits(e, 23, 384 * 23 / 8, 216 * 23 / 8));
    /* not smoke: a thumbnail with a depth buffer of its own, puffs without the copy, unblended, another size, 256x144 */
    static TsState t; ts_frame(&t, 1, 23, 16);
    { TsPass a = P(D, 0, 384, 216), b = P(C, 0x3000000, 384, 216); ts_note(&t, &a, 0); ts_note(&t, &b, 1); CHECK(t.n == 0); }
    { TsPass a = P(D, 0, 640, 360), b = P(C, D, 640, 360); ts_note(&t, &a, 0); ts_note(&t, &b, 0); CHECK(t.n == 0);
      TsPass m = P(SCENE, 0, 640, 360); ts_note(&t, &m, 0); ts_note(&t, &b, 1); CHECK(t.n == 0); }
    { TsPass a = P(D, 0, 512, 288), b = P(C, D, 640, 360); ts_note(&t, &a, 0); ts_note(&t, &b, 1); CHECK(t.n == 0); }
    cloud(&t, 256, 144); CHECK(t.n == 0);
    { TsPass a = P(D, 0, 640, 360), b = P(C, D, 640, 360); a.fmt = b.fmt = 0x3128; ts_note(&t, &a, 0); ts_note(&t, &b, 1); CHECK(t.n == 0); }
    /* off: nothing is looked at */
    static TsState o; ts_frame(&o, 1, 8, 8); cloud(&o, 640, 360); CHECK(o.n == 0 && !ts_note_cube(&o, 0x4D40000, 256, 511, 0x7FC00));
    /* the scale moves only once it has stayed, while there is smoke */
    ts_frame(&s, 10, 23, 16); cloud(&s, 640, 360);
    for (int i = 11; i < 15; i++) { ts_frame(&s, i, 15, 16); cloud(&s, 640, 360); } CHECK(s.smoke8 == 23);
    for (int i = 15; i < 60; i++) { ts_frame(&s, i, 15, 16); cloud(&s, 640, 360); } CHECK(s.smoke8 == 15);
    /* the reflection cube */
    static TsState c; const uint32_t F = 0x4D40000, S = 0x7FC00;
    ts_frame(&c, 1, 8, 16); CHECK(ts_note_cube(&c, F, 256, 511, S) == 1); CHECK(ts_note_cube(&c, F, 256, 511, S) == 0);
    CHECK(!ts_note_cube(&c, 0x5780000, 32, 32, 0x1000));
    ts_frame(&c, 2, 8, 16);
    for (int f = 0; f < 6; f++) { e = ts_find(&c, F + f * S, 256, 511); CHECK(e && e->f8 == 16); }
    CHECK(!ts_find(&c, F + 6 * S, 256, 511)); CHECK(!ts_find(&c, F + 256 * 1024, 256, 511)); CHECK(!ts_find(&c, F - S, 256, 511));
    CHECK(!ts_find(&c, F, 256, 48)); CHECK(!ts_find(&c, F, 512, 512));              /* a name plate, another picture */
    CHECK(ts_held(&c, F + S, 16, 128, 384) != 0);                                   /* only its smaller levels */
    ts_frame(&c, 3, 8, 32); e = ts_find(&c, F, 256, 511); CHECK(e && e->f8 == 32);
    ts_frame(&c, 4, 8, 8); CHECK(!ts_find(&c, F, 256, 511));
    ts_frame(&c, 200, 8, 16); CHECK(!ts_find(&c, F, 256, 511));                     /* not sampled for a while */
    /* something else keeps drawing there: given up, once */
    ts_note_cube(&c, F, 256, 511, S); int gave = 0;
    for (int i = 0; i < 40; i++) gave += ts_remade(&c, &c.e[0]);
    CHECK(gave == 1 && !ts_find(&c, F, 256, 511));
    /* the table never overflows */
    static TsState m; for (int i = 0; i < 2000; i++) { ts_frame(&m, i * 3 + 1, 23, 16); ts_note_cube(&m, 0x1000000 + i * 0x400000u, 256, 511, S); }
    CHECK(m.n == TS_MAX);
    if (!bad) printf("PASS\n");
    return bad != 0;
}
"""

ap = argparse.ArgumentParser()
ap.add_argument("--runtime", default=os.environ.get("PS3RECOMP_DIR") or str(REPO / "scratch/runtime"))
a = ap.parse_args()
cc = shutil.which("clang") or r"C:\Program Files\LLVM\bin\clang.exe"
with tempfile.TemporaryDirectory() as d:
    c = pathlib.Path(d) / "t.c"; c.write_text(HARNESS)
    exe = pathlib.Path(d) / "t.exe"
    if subprocess.run([cc, "-O1", "-Wall", "-Wextra", "-Werror", "-Wno-unused-function", "-I", a.runtime, "-D_CRT_SECURE_NO_WARNINGS", str(c), "-o", str(exe)]).returncode:
        sys.exit("does not compile")
    sys.exit(subprocess.run([str(exe)]).returncode)
