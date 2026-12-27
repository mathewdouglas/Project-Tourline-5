"""Guest copies keep the texture bytes of pictures that are not drawn yet
(RSX_COPY_SNAP_REPLAY, RSX_COPY_SNAP_ALL).

The game moves textures in video memory (NV0039). The walker makes the move,
while the replay thread may still have to read the old bytes for the picture
before. rsx_d3d12_before_guest_copy keeps them; waiting for the replay instead
costs a whole picture's replay time.

Compiles the production functions from the runtime's D3D12 backend with small
stand-ins and plays random pictures: textures, cubes, cubes with borders and
textures bound again in another size, with overlapping moves in between.
Checks, with RSX_COPY_SNAP_ALL=1:
  - every texture both pictures bound reads as it was when it was bound;
  - the walker never waits;
and with =0 that a cube still makes it wait, so the test sees the difference.
Also checks in the source that entries are published after they are filled and
that a frame's table is reset when it is taken for recording again.

No game data or GPU required. Set PS3RECOMP_DIR to the runtime
(default ../ps3recomp-tourline5).
"""
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "diag"))
from clang_env import find_clang_cl
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'diag'))
from backend_text import backend_text  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
RUNTIME = Path(os.environ.get("PS3RECOMP_DIR", ROOT.parent / "ps3recomp-tourline5"))

SOURCE = r"""
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint64_t u64; typedef uint32_t u32; typedef uint16_t u16; typedef uint8_t u8;
typedef unsigned long long ULONGLONG; typedef long LONG;
#define RSX_TEX_UNITS 16
#define MAX_DRAWS 512
static const char* t_all;
static char* test_getenv(const char* n) { return !strcmp(n, "RSX_COPY_SNAP_ALL") ? (char*)t_all : NULL; }
#define getenv test_getenv
typedef struct { u32 row_bytes, rows; } rsx_tex_layout;
static void rsx_texture_layout(u32 fmt, u32 w, u32 h, rsx_tex_layout* l) { l->row_bytes = w * (1u + (fmt & 3u)); l->rows = h; }
typedef struct { u32 off, fmt, w, h, depth, mips; u8 set, cube; } TexRec;
typedef struct { int is_vp, is_clear; TexRec tex[RSX_TEX_UNITS]; } D3D12DrawRecord;
/* SNAPMAX */
typedef struct {
    D3D12DrawRecord draws[MAX_DRAWS]; u32 draw_count;
    struct { u32 off, nbytes, cap; u8* buf; } snap[TEX_SNAP_MAX]; int snap_n;
    struct { u32 off, nb; u8 cube; } ts[2048]; u32 ts_n, ts_upto; u16 ts_hidx[4096]; u32 ts_hn;
} FrameSet;
static FrameSet s_frs[2];
static FrameSet* t_cur;                       /* whose bytes are asked for */
#define FR t_cur
static FrameSet* volatile s_rt_job; static volatile LONG s_rt_busy;
volatile int g_ps3_ab;
uint8_t* vm_base;
static int rt_on(void) { return 1; }
static void tex_snap_gen_bump(void) {}
void rsx_d3d12_prep_drain(void) {}
#define PS3_FREC_COUNT(i) ((void)0)
static int waits;
#define PS3_FREC(k, a, b, c) ((void)(a), waits++)
static double perf_now(void) { return 0; }
static ULONGLONG clk; static ULONGLONG GetTickCount64(void) { return clk; }
static void Sleep(unsigned n) { (void)n; clk += 10; }
#define MemoryBarrier() ((void)0)
/* PRODUCTION */
#define VM (4u << 20)
static u32 seed = 7;
static u32 rnd(void) { seed = seed * 1664525u + 1013904223u; return seed >> 8; }
typedef struct { u32 off, nb; u8 cube; u8* was; } Bound;
static Bound bound[2][4096]; static u32 nbound[2];
static void draw(int fi)
{
    FrameSet* f = &s_frs[fi];
    if (f->draw_count >= MAX_DRAWS) return;
    D3D12DrawRecord* d = &f->draws[f->draw_count++];
    memset(d, 0, sizeof *d); d->is_vp = 1;
    for (int u = 0; u < 4; u++) {
        TexRec* t = &d->tex[u];
        const u32 r = rnd();
        t->set = 1; t->off = 0x1000u + (r % 180u) * 0x4000u; t->fmt = r % 3; t->cube = (r % 5) == 0 ? ((r % 2) ? 3 : 1) : 0;
        t->w = t->h = 8u << (r % 4); t->mips = t->cube & 2 ? 1 : 1 + r % 4; t->depth = 1;
        const u32 nb = tex_rec_span(t->fmt, t->w, t->h, t->depth, t->mips, t->cube);
        /* What this picture must see there: only the first binding of a place counts (one version a picture),
         * and only when the place was not moved over since the picture began. */
        u32 k = 0; while (k < nbound[fi] && bound[fi][k].off != t->off) k++;
        if (k < nbound[fi]) { t->set = 0; continue; }
        Bound* b = &bound[fi][nbound[fi]++];
        b->off = t->off; b->nb = nb; b->cube = t->cube; b->was = (u8*)malloc(nb); memcpy(b->was, vm_base + t->off, nb);
    }
}
static u32 check(int fi)
{
    u32 bad = 0;
    t_cur = &s_frs[fi];
    for (u32 k = 0; k < nbound[fi]; k++) {
        const Bound* b = &bound[fi][k];
        if (memcmp(tex_src(b->off, b->nb), b->was, b->nb)) bad++;
    }
    return bad;
}
int main(int argc, char** argv)
{
    t_all = argc > 1 ? argv[1] : "1";
    vm_base = (u8*)malloc(VM + 65536);
    for (u32 i = 0; i < VM; i++) vm_base[i] = (u8)rnd();
    u32 bad = 0, tex = 0, kept = 0, copies = 0;
    int rec = 0;
    for (int frame = 0; frame < 300; frame++) {
        FrameSet* f = &s_frs[rec];
        for (u32 k = 0; k < nbound[rec]; k++) free(bound[rec][k].was);
        nbound[rec] = 0; f->draw_count = f->ts_n = f->ts_upto = 0;
        for (int k = 0; k < f->snap_n; k++) f->snap[k].nbytes = 0;
        f->snap_n = 0;
        s_rt_job = &s_frs[rec ^ 1]; s_rt_busy = frame > 0;
        const u32 nd = 5 + rnd() % 60;
        for (u32 d = 0; d < nd; d++) {
            draw(rec);
            if (rnd() % 12 == 0) {      /* the game slides a block down */
                const u32 len = 0x100u + rnd() % 0x9000u, dst = 0x1000u + rnd() % (VM / 2), src = dst + 0x80u * (1 + rnd() % 2000u);
                t_cur = f;
                rsx_d3d12_before_guest_copy(dst, len);
                memmove(vm_base + dst, vm_base + src, len); copies++;
            }
        }
        if (frame) { bad += check(rec ^ 1); tex += nbound[rec ^ 1]; }   /* the replay reads last */
        bad += check(rec); tex += nbound[rec]; kept += (u32)s_frs[rec].snap_n;
        rec ^= 1;
    }
    printf("RSX_COPY_SNAP_ALL=%s: %u textures read, %u copies, %u kept, %d waits, %u wrong\n", t_all, tex, copies, kept, waits, bad);
    if (t_all[0] == '1') return bad || waits || !kept;
    return !waits;                       /* the old way must show what the new one removes */
}
"""


def cut(code, a, b):
    i = code.index(a)
    return code[i:code.index(b, i)]


def main():
    src = backend_text(RUNTIME)
    fn = cut(src, "void rsx_d3d12_before_guest_copy(u32 ea, u32 len)", "/* The frame being recorded: keep the bytes its draws bound. */")
    fill = fn.index("memcpy(job->snap[n0].buf, vm_base + off, nb);")
    over = fn.index("memcpy(job->snap[n0].buf, job->snap[i].buf", fill)
    publish = fn.index("job->snap_n = n0 + 1;", fn.index("MemoryBarrier();", over))
    assert fill < over < publish, "an entry must be filled before it is published"
    swap = cut(src, "static void rt_submit(void)", "nxt->parity = job->parity ^ 1;")
    assert "rt_wait_idle();" in swap and "nxt->snap[k].nbytes = 0;" in swap and "nxt->snap_n = 0;" in swap, \
        "the walker must own the frame set before resetting it"

    prod = "\n".join([
        cut(src, "static const u8* tex_src(u32 off, u32 nbytes);", "static int tex_slot_unchanged("),
        cut(src, "static u32 tex_rec_bytes(", "/* Texture replacement (rsx_d3d12_backend.h)"),
        cut(src, "/* The bytes to upload texture `off` from:", "/* After the frame's replay: the copies are spent. */"),
    ])
    snapmax = re.search(r"#define TEX_SNAP_MAX \d+", src).group(0)
    with tempfile.TemporaryDirectory() as td:
        c = Path(td) / "snap.c"
        exe = c.with_suffix(".exe")
        c.write_text(SOURCE.replace("/* SNAPMAX */", snapmax).replace("/* PRODUCTION */", prod), encoding="utf-8")
        subprocess.run([find_clang_cl(), "/nologo", "/O2", "/std:c17", "-Wno-unused-function", "-Wno-deprecated-declarations",
                        str(c), f"/Fe:{exe}"], cwd=td, check=True)
        for mode in ("1", "0"):
            subprocess.run([str(exe), mode], cwd=td, check=True)
    print("[PASS] pictures keep the bytes they bound, without waiting")


if __name__ == "__main__":
    main()
