"""Offline verification for DXR snow/particle swarm filtering, glass cubemap size check,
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

# 3. Extract and compile the real swarm guard + rtm_new_meshes_cap C functions.
sw_start = dxr_txt.index("#define DXR_SWARM_OBJ_SLOTS")
sw_end = dxr_txt.index("static void dxr_record_draw(")
swarm_code = dxr_txt[sw_start:sw_end]

nm_start = mesh_txt.index("static u32 rtm_new_meshes_cap(")
nm_end = mesh_txt.index("\nstatic const char k_rtm_decode_hlsl", nm_start)
new_mesh_code = mesh_txt[nm_start:nm_end]

SRC = r"""
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef unsigned int u32;
typedef unsigned short u16;
typedef unsigned long long u64;
#define RTM_DRAWS 4096u

static int g_env_swarm = 128;
static int g_env_new_meshes = 192;
static int rt_env_int(const char* name, int def) {
    if (!strcmp(name, "RSX_RT_SWARM_CAP")) return g_env_swarm;
    if (!strcmp(name, "RSX_RT_NEW_MESHES")) return g_env_new_meshes;
    return def;
}

typedef struct { u32 d, mat, gen, solid, fp; int world; u32 obj; int gone; } RtmDraw;
typedef struct { RtmDraw draws[2][RTM_DRAWS]; u32 n[2]; } RsxRtmState;
static RsxRtmState s_rtm_real;
static RsxRtmState* s_rtm_ptr = &s_rtm_real;
#define s_rtm (*s_rtm_ptr)

""" + swarm_code + "\n" + new_mesh_code + r"""

static void add_draw(u32 par, u32 obj, u32 fp, int world) {
    u32 n = s_rtm.n[par];
    if (n < RTM_DRAWS) {
        s_rtm.draws[par][n].d = n;
        s_rtm.draws[par][n].fp = fp;
        s_rtm.draws[par][n].obj = obj;
        s_rtm.draws[par][n].world = world;
        s_rtm.draws[par][n].gone = 0;
        s_rtm.n[par] = n + 1u;
    }
}
static u32 count_live(u32 par, u32 fp) {
    u32 c = 0;
    for (u32 i = 0; i < s_rtm.n[par]; i++)
        if (!s_rtm.draws[par][i].gone && s_rtm.draws[par][i].fp == fp) c++;
    return c;
}
static int run_frame_draw(u32 par, u32 obj, u32 fp, u32 ntris, int world, u64 frame) {
    if (!world && dxr_swarm_is_banned(par, fp, ntris, frame)) return 0;
    if (!world && dxr_swarm_note(par, obj, fp, ntris, frame)) return 0;
    add_draw(par, obj, fp, world);
    return 1;
}

int main(void) {
    /* A) rtm_new_meshes_cap defaults to 192 */
    if (rtm_new_meshes_cap() != 192u) { printf("FAIL cap default %u\n", rtm_new_meshes_cap()); return 1; }

    /* B) Ahrweiler - Winter simulation: 21 static + 240 car draws (30 per FP) + 1800 snow draws (fp=0x0890E981, 57 tris) */
    s_rtm.n[0] = 0;
    dxr_swarm_begin_frame();
    for (u32 i = 0; i < 21; i++) run_frame_draw(0, 0, 0x080EAD81u, 40, 1, 100);
    for (u32 i = 0; i < 240; i++) run_frame_draw(0, 1, 0x080E0001u + (i / 30u) * 16u, 80 + (i % 100), 0, 100);
    for (u32 i = 0; i < 1800; i++) run_frame_draw(0, 2, 0x0890E981u, 57, 0, 100);
    if (count_live(0, 0x0890E981u) != 0) { printf("FAIL snow frame 1 live=%u\n", count_live(0, 0x0890E981u)); return 1; }
    if (count_live(0, 0x080EAD81u) != 21) { printf("FAIL static lost\n"); return 1; }
    if (count_live(0, 0x080E0001u) != 30) { printf("FAIL car lost\n"); return 1; }

    /* Frame 2: snow skipped immediately via O(1) ban check */
    s_rtm.n[1] = 0;
    dxr_swarm_begin_frame();
    u32 admitted = 0;
    for (u32 i = 0; i < 1800; i++) admitted += (u32)run_frame_draw(1, 2, 0x0890E981u, 57, 0, 101);
    if (admitted != 0) { printf("FAIL snow frame 2 admitted=%u\n", admitted); return 1; }

    /* C) Bern - Market Street pedestrians: 457 draws, 4 per obj, 110-185 tris -> 0 skipped */
    s_rtm.n[0] = 0;
    dxr_swarm_begin_frame();
    for (u32 i = 0; i < 457; i++) run_frame_draw(0, 10u + (i / 4u), 0x08B0BA01u, 110u + (i % 76u), 0, 102);
    if (count_live(0, 0x08B0BA01u) != 457) { printf("FAIL bern pedestrians live=%u\n", count_live(0, 0x08B0BA01u)); return 1; }

    /* D) 16-car Monza: 16 cars x 40 draws of same paint FP (some > 128 tris) -> 0 skipped */
    s_rtm.n[0] = 0;
    dxr_swarm_begin_frame();
    for (u32 c = 0; c < 16; c++)
        for (u32 i = 0; i < 40; i++)
            run_frame_draw(0, 100u + c, 0x05E0C481u, i == 0 ? 350u : 60u, 0, 103);
    if (count_live(0, 0x05E0C481u) != 640) { printf("FAIL monza 16 cars live=%u\n", count_live(0, 0x05E0C481u)); return 1; }

    /* E) Cross-object small-draw swarm: 700 draws split across 350 objs (<= 57 tris) -> purged! */
    s_rtm.n[0] = 0;
    dxr_swarm_begin_frame();
    for (u32 i = 0; i < 700; i++) run_frame_draw(0, 1000u + (i / 2u), 0x09990001u, 40, 0, 104);
    if (count_live(0, 0x09990001u) != 0) { printf("FAIL cross-obj swarm live=%u\n", count_live(0, 0x09990001u)); return 1; }

    /* F) Large-draw auto-unban + restore */
    s_rtm.n[0] = 0;
    dxr_swarm_begin_frame();
    for (u32 i = 0; i < 130; i++) run_frame_draw(0, 5, 0x07770001u, 32, 0, 105);
    if (count_live(0, 0x07770001u) != 0) { printf("FAIL pre-unban live=%u\n", count_live(0, 0x07770001u)); return 1; }
    run_frame_draw(0, 5, 0x07770001u, 250, 0, 105);
    if (count_live(0, 0x07770001u) != 129) { printf("FAIL post-unban restore live=%u\n", count_live(0, 0x07770001u)); return 1; }

    /* G) 60-frame expiry */
    s_rtm.n[0] = 0;
    dxr_swarm_begin_frame();
    if (!run_frame_draw(0, 2, 0x0890E981u, 57, 0, 200)) { printf("FAIL expiry at frame 200\n"); return 1; }

    /* H) ray_dxr_place static-world promotion unban */
    dxr_swarm_unban(0x09990001u);
    s_rtm.n[0] = 0;
    dxr_swarm_begin_frame();
    if (!run_frame_draw(0, 2, 0x09990001u, 40, 0, 106)) { printf("FAIL manual unban\n"); return 1; }

    printf("ALL SWARM GUARD TESTS PASSED\n");
    return 0;
}
"""
clang = shutil.which("clang") or r"C:\Program Files\LLVM\bin\clang.exe"
with tempfile.TemporaryDirectory() as d:
    c = pathlib.Path(d, "rt_snow_guard.c")
    c.write_text(SRC, encoding="utf-8")
    exe = pathlib.Path(d, "rt_snow_guard.exe")
    subprocess.run([clang, "-O2", "-Wall", "-Wextra", "-Werror", "-o", str(exe), str(c)], check=True)
    r = subprocess.run([str(exe)], capture_output=True, text=True)
print(r.stdout, end="")
if r.returncode != 0:
    print(r.stderr, file=sys.stderr)
print("PASS" if r.returncode == 0 else f"FAIL ({r.returncode})")
sys.exit(r.returncode != 0)
