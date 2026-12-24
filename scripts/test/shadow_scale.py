"""Which shadow maps are held larger, and when they may change (libs/video/rsx_shadow_scale.h), on made-up frames.

    python scripts/test/shadow_scale.py [--runtime DIR]
"""
import argparse, os, pathlib, shutil, subprocess, sys, tempfile

REPO = pathlib.Path(__file__).resolve().parents[2]
HARNESS = r"""
#include <stdio.h>
#include "libs/video/rsx_shadow_scale.h"
static int bad;
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); bad++; } } while (0)
enum { SUN = 0x5380000, LIGHT = 0x5080000, SCENE = 0x2880000 };
static void sun(SmState* s, uint64_t f) {      /* three parts, each capped at its own last row, then the lookup */
    s->batch++;
    sm_drawn(s, f, SUN, 1024, 682); sm_drawn(s, f, SUN, 1024, 1365); sm_drawn(s, f, SUN, 1024, 2048);
}
int main(void) {
    CHECK(sm_scale(0, 0, 7000, 0) == 2 && sm_scale(0, 1, 9000, 0) == 1 && sm_scale(0, 0, 3500, 0) == 1 && sm_scale(0, 0, 7000, 1) == 1);
    CHECK(sm_scale(1, 0, 9000, 0) == 1 && sm_scale(2, 1, 0, 1) == 2 && sm_scale(4, 1, 0, 0) == 4 && sm_scale(3, 0, 0, 0) == 2);
    static SmState s; SmEnt* e; uint64_t f;
    for (f = 1; f <= 8; f++) { sun(&s, f); CHECK(!sm_steady(&s, sm_at(&s, SUN), f)); sm_read(&s, f, SUN, 1024, 2048); sm_read(&s, f, SUN, 1024, 2048); }
    e = sm_at(&s, SUN); CHECK(e && e->runs == 8 && e->w == 1024 && e->h == 2048);
    CHECK(!(s.batch++, sm_steady(&s, e, 8)));                 /* a second batch of the same frame: drawn already */
    s.batch++; CHECK(!sm_steady(&s, e, 9));                   /* a frame that has not drawn it */
    sun(&s, 9); CHECK(sm_steady(&s, e, 9));
    CHECK(sm_want(e, 9, 2) == 2 && sm_want(e, 9, 4) == 4 && sm_want(e, 9, 1) == 1);
    /* only one part drawn (fewer cascades chosen): still the same map */
    s.batch++; sm_drawn(&s, 10, SUN, 1024, 682); CHECK(sm_steady(&s, e, 10));
    /* a pass that does not fit */
    s.batch++; sm_drawn(&s, 11, SUN, 2048, 2048); CHECK(!sm_steady(&s, e, 11));
    sm_rest(e, 11); CHECK(sm_want(e, 12, 2) == 1 && sm_want(e, 11 + SM_REST, 2) == 2);
    /* drawn once and kept */
    static SmState k; k.batch++; sm_drawn(&k, 1, LIGHT, 1024, 1024);
    for (f = 1; f < 40; f++) { k.batch++; sm_read(&k, f, LIGHT, 1024, 1024); } CHECK(sm_at(&k, LIGHT)->runs == 1 && !sm_steady(&k, sm_at(&k, LIGHT), 39));
    /* drawn now and then */
    for (f = 100; f < 200; f += 5) { k.batch++; sm_drawn(&k, f, LIGHT, 1024, 1024); sm_read(&k, f, LIGHT, 1024, 1024); CHECK(!sm_steady(&k, sm_at(&k, LIGHT), f)); }
    /* never read as a shadow map: a depth pass of the scene */
    for (f = 1; f < 40; f++) { k.batch++; sm_drawn(&k, f, SCENE, 1280, 1080); CHECK(!sm_steady(&k, sm_at(&k, SCENE), f) && sm_want(sm_at(&k, SCENE), f, 2) == 1); }
    sm_read(&k, 50, 0x123000, 1024, 1024); CHECK(!sm_at(&k, 0x123000));
    /* two sizes in one frame at one address: neither */
    static SmState t; for (f = 1; f < 40; f++) { t.batch++; sm_drawn(&t, f, SUN, 512, 512); e = sm_at(&t, SUN); CHECK(!sm_steady(&t, e, f));
        sm_read(&t, f, SUN, 512, 512); sm_read(&t, f, SUN, 1024, 1024); }
    /* limits */
    SmEnt b = { 0 }; b.w = 2048; b.h = 4096; CHECK(sm_want(&b, 1, 4) == 2); b.w = 2048; b.h = 2048; CHECK(sm_want(&b, 1, 4) == 4);
    b.w = b.h = 128; CHECK(sm_want(&b, 1, 2) == 1); b.w = b.h = 4096; CHECK(sm_want(&b, 1, 2) == 1); b.w = b.h = 512; b.failed = 1; CHECK(sm_want(&b, 1, 2) == 1);
    /* a full table keeps what is in use */
    static SmState q; for (int i = 0; i < 12; i++) { q.batch++; sm_drawn(&q, 5, 0x1000 * (i + 1), 512, 512); } CHECK(q.n == SM_MAX && sm_at(&q, 0x1000) && !sm_at(&q, 0x9000));
    sm_drawn(&q, 500, 0x9000, 512, 512); CHECK(q.n == SM_MAX && sm_at(&q, 0x9000));
    printf(bad ? "FAILED: %d\n" : "PASS: shadow maps held larger\n", bad);
    return bad != 0;
}
"""

ap = argparse.ArgumentParser()
ap.add_argument('--runtime', default=os.environ.get('PS3RECOMP_DIR') or str(REPO / 'scratch' / 'runtime'))
a = ap.parse_args()
cl = shutil.which('clang') or r'C:\Program Files\LLVM\bin\clang.exe'
with tempfile.TemporaryDirectory() as d:
    src, exe = pathlib.Path(d, 't.c'), pathlib.Path(d, 't.exe')
    src.write_text(HARNESS)
    subprocess.run([cl, '-O1', '-Wall', '-Wno-unused-function', '-I', a.runtime, str(src), '-o', str(exe)], check=True)
    sys.exit(subprocess.run([str(exe)]).returncode)
