"""Offline verification for keeping falling snow out of the rays' scene (RSX_RT_SPECK), glass cubemap size check,
new-BLAS per-frame cap, and the 600-frame [dxr] log throttle fix.
Usage: python scripts/test/rt_snow_guard.py [runtime]"""
import os, pathlib, re, shutil, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
rt = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else os.environ.get("PS3RECOMP_DIR") or ROOT / "scratch/runtime")
dxr_txt = (rt / "libs/video/rsx_rt_dxr.h").read_text(encoding="utf-8")
mesh_txt = (rt / "libs/video/rsx_rt_mesh.h").read_text(encoding="utf-8")

# 1. Verify the per-frame [dxr] stderr spam bug (missing braces / stray semicolon) is fixed.
m_log = re.search(
    r"if \(!s_dxr\.passes\+\+ \|\| s_dxr\.passes % 600 == 0\)\s*\{([^}]*)\}",
    dxr_txt,
    re.S,
)
assert m_log, "Expected braced block for 600-frame [dxr] summary log"
block = m_log.group(1)
assert "[dxr] last movement:" in block, "Missing last movement line inside 600-frame if-block"
assert "parts stand still" in block, "Missing parts stand still line inside 600-frame if-block"
assert "[dxr] pass #%llu" in block, "Missing pass #%llu line inside 600-frame if-block"
print("check 1 (600-frame [dxr] log block): OK")

# 2. Verify RSX_RT_GLASS_CUBE check is wired in dxr_record_draw.
assert "dxr_glass_cube_min()" in dxr_txt, "Missing dxr_glass_cube_min() helper"
assert "dr->tex[u].w >= min_cube && dr->tex[u].h >= min_cube" in dxr_txt, "Missing cubemap size check in glass filter"
print("check 2 (RSX_RT_GLASS_CUBE wiring): OK")

# 3. The check runs at the scene's end, after the places are known.
scene = (rt / "libs/video/d3d12/scene.inc").read_text(encoding="utf-8")
assert scene.index("mv_place_objects(VP, s_mvo[best_i].vp);") < scene.index("ray_dxr_specks(FR->parity & 1u, s_d3d.frame_count);"), "wrong order"
assert "s_rtm_piece = -1.0f;" in dxr_txt and "g->piece = s_rtm_piece; g->span = s_rtm_span; g->tris = s_rtm_tris;" in mesh_txt, "sizes are not kept"
sw_start = dxr_txt.index("#define DXR_CROWDS ")
sw_end = dxr_txt.index("static void dxr_record_draw(")
swarm_code = dxr_txt[sw_start:sw_end]

nm_start = mesh_txt.index("static u32 rtm_new_meshes_cap(")
nm_end = mesh_txt.index("\nstatic const char k_rtm_decode_hlsl", nm_start)
new_mesh_code = mesh_txt[nm_start:nm_end]

SRC = r"""
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
typedef unsigned int u32;
typedef unsigned short u16;
typedef unsigned long long u64;
#define RTM_DRAWS 4096u

static int g_speck = 30, g_cap = 128;
static int rt_env_int(const char* name, int def) {
    if (!strcmp(name, "RSX_RT_SWARM_CAP")) return g_cap;
    if (!strcmp(name, "RSX_RT_SPECK")) return g_speck;
    return def;
}
typedef struct { u32 fp, tris; int world, gone; float piece, span, M[12]; } RtmDraw;
typedef struct { RtmDraw draws[2][RTM_DRAWS]; u32 n[2]; } RsxRtmState;
static RsxRtmState s_rtm_real;
static RsxRtmState* s_rtm_ptr = &s_rtm_real;
#define s_rtm (*s_rtm_ptr)

""" + swarm_code + "\n" + new_mesh_code + r"""

/* One draw, as dxr_record_draw() takes it: pieces of this size over this far, in units of <scale> metres. */
static u32 s_measured;
static void draw(u32 fp, u32 tris, float piece, float span, float scale, int world, u64 frame) {
    const int ask = world || !dxr_speck_size() || !dxr_swarm_cap() ? 0 : dxr_speck_ask(fp, tris, frame);
    if (ask == 1) return;
    RtmDraw* g = &s_rtm.draws[0][s_rtm.n[0]++];
    memset(g, 0, sizeof *g);
    g->fp = fp; g->tris = tris; g->world = world; g->piece = -1.0f;
    if (ask == 2 && piece >= 0.0f) { g->piece = piece; g->span = span; s_measured++; }
    g->M[0] = g->M[5] = g->M[10] = scale; g->M[3] = 10.0f;
}
static u32 live(u32 fp) {
    u32 c = 0;
    for (u32 i = 0; i < s_rtm.n[0]; i++) c += !s_rtm.draws[0][i].gone && s_rtm.draws[0][i].fp == fp;
    return c;
}
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL " __VA_ARGS__); printf("\n"); return 1; } } while (0)
enum { SNOW = 0x0890E981, TRACK = 0x080EAD81, PEOPLE = 0x08B0BB01, PAINT = 0x05E0C581, BOLT = 0x05E0C681, WIRE = 0x05E0C781, BLIND = 0x05E0C881, FEW = 0x05E0C981 };

int main(int argc, char** argv) {
    if (argc > 2) { g_speck = atoi(argv[1]); g_cap = atoi(argv[2]); }
    const int on = g_speck && g_cap;
    CHECK(rtm_new_meshes_cap() == 192u, "cap default %u", rtm_new_meshes_cap());
    for (u64 f = 1000; f < 3000; f++) {
        s_rtm.n[0] = 0; s_measured = 0;
        const int turned = f >= 2000;      /* from here on one draw of the snow's program is a solid thing */
        for (u32 i = 0; i < 700; i++) draw(TRACK, 40, 0.1f, 9.0f, 1.0f, 1, f);
        for (u32 i = 0; i < 1800; i++) draw(SNOW, 127 + i % 3, 5.0f, 900.0f + (float)(i % 7) * 200.0f, 0.01f, 0, f);     /* 5 cm over 9 to 21 m */
        for (u32 i = 0; i < 20; i++) draw(SNOW, 128, 5.0f, 900.0f, 0.01f, 1, f);     /* the same program on the track */
        if (turned) draw(SNOW, 400, 50.0f, 170.0f, 0.01f, 0, f);
        for (u32 i = 0; i < 457; i++) draw(PEOPLE, 110 + i % 76, 0.15f, 1.7f, 1.0f, 0, f);
        for (u32 i = 0; i < 640; i++) draw(PAINT, 60, i % 40u ? 0.02f : 0.4f, i % 40u ? 0.1f : 2.5f, 1.0f, 0, f);
        for (u32 i = 0; i < 150; i++) draw(BOLT, 60, 0.01f, 0.05f, 1.0f, 0, f);      /* tiny, but each in one piece */
        for (u32 i = 0; i < 150; i++) draw(WIRE, 64, 0.29f, 4.0f, 1.0f, 0, f);       /* long and thin */
        for (u32 i = 0; i < 150; i++) draw(BLIND, 60, -1.0f, 0.0f, 1.0f, 0, f);      /* not to be measured */
        for (u32 i = 0; i < 128; i++) draw(FEW, 128, 0.05f, 15.0f, 1.0f, 0, f);      /* strewn, but no crowd */
        ray_dxr_specks(0, f);
        /* frame 1000: seen; 1001: measured, out; 2000: the solid thing comes, the rest was skipped; 2001: all measured, all in */
        const u32 snow = !on || f == 1000 ? 1820u + (u32)turned : !turned ? 20u : f == 2000 ? 21u : 1821u;
        CHECK(live(SNOW) == snow, "snow at %llu: %u", f, live(SNOW));
        if (on && f > 1001 && !turned) CHECK(s_measured <= 457u + 640u + 150u * 2u, "still measured at %llu: %u", f, s_measured);
        CHECK(live(TRACK) == 700 && live(PEOPLE) == 457 && live(PAINT) == 640 && live(BOLT) == 150, "lost something at %llu", f);
        CHECK(live(WIRE) == 150 && live(BLIND) == 150 && live(FEW) == 128, "lost something small at %llu", f);
    }
    /* Not seen for a second: measured again, as anything may have the program's address by then */
    for (u64 f = 5000; f < 5200; f += f == 5009 ? 100u : 1u) {
        s_rtm.n[0] = 0;
        const int people = f > 5009;
        for (u32 i = 0; i < 500; i++) draw(SNOW + 0x800, 100, people ? 0.2f : 0.05f, people ? 1.7f : 15.0f, 1.0f, 0, f);
        ray_dxr_specks(0, f);
        CHECK(live(SNOW + 0x800) == (on && f > 5000 && !people ? 0u : 500u), "another scene at %llu: %u", f, live(SNOW + 0x800));
    }
    /* More programs than there are places for: nothing breaks, nothing solid goes */
    for (u64 f = 6000; f < 6100; f++) {
        s_rtm.n[0] = 0;
        for (u32 i = 0; i < 4000; i++) draw(0x09000001u + (i % 30u) * 0x80u, 50, 0.5f, 1.0f, 1.0f, 0, f);
        ray_dxr_specks(0, f);
        for (u32 i = 0; i < 4000; i++) CHECK(!s_rtm.draws[0][i].gone, "many programs");
    }
    for (u64 f = 6100; f < 6110; f++) {
        s_rtm.n[0] = 0;
        for (u32 i = 0; i < 4000; i++) draw(0x0A000001u + i * 0x80u, 50, 0.1f, 1.0f, 1.0f, 0, f);
        ray_dxr_specks(0, f);
    }
    printf("RSX_RT_SPECK=%d RSX_RT_SWARM_CAP=%d: passed\n", g_speck, g_cap);
    return 0;
}
"""
clang = shutil.which("clang") or r"C:\Program Files\LLVM\bin\clang.exe"
with tempfile.TemporaryDirectory() as d:
    c = pathlib.Path(d, "rt_snow_guard.c")
    c.write_text(SRC, encoding="utf-8")
    exe = pathlib.Path(d, "rt_snow_guard.exe")
    subprocess.run([clang, "-O2", "-Wall", "-Wextra", "-Werror", "-o", str(exe), str(c)], check=True)
    runs = [subprocess.run([str(exe), *a], capture_output=True, text=True) for a in (["30", "128"], ["0", "128"], ["30", "0"])]
bad = 0
for r in runs:
    print(r.stdout, end="")
    bad |= r.returncode
    if r.returncode:
        print(r.stderr, file=sys.stderr)
print("FAIL" if bad else "PASS")
sys.exit(bad != 0)
