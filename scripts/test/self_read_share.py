"""Check self-read snapshot reuse and two-pass filter dependencies.

GT5's headlamp glass samples the scene it draws into (unit 10). Every glass
draw took a full snapshot of the 3440x1440 scene: three layers per premium car,
in the main view and the rear-view mirror, up to 1.3 GB of copies a frame in a
user's Monza report (RTX 4060, GPU-bound at 23 FPS). The game draws the three
layers after one texture-cache invalidate and can share a snapshot.
Depthless, unblended filters need the preceding pass even with the same
invalidate count, viewport and scissor. Only the targets the program samples
are copied (RSX_SELF_READ_ONLY), and a
multisampled target is resolved straight into the snapshot (RSX_SELF_RESOLVE).

This compiles the real self_region() and self_capture_at() from the backend
with stub copies and checks when a snapshot is shared and when it is taken
again, then checks the wiring in the source.
"""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'diag'))
from backend_text import backend_text  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
RUNTIME = Path(os.environ.get("PS3RECOMP_DIR", ROOT.parent / "ps3recomp-tourline5"))

HARNESS = r'''
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
typedef unsigned char u8; typedef unsigned u32; typedef long LONG; typedef unsigned UINT;
typedef int ID3D12Resource;
typedef struct { LONG left, top, right, bottom; } D3D12_RECT;
typedef struct { UINT left, top, front, right, bottom, back; } D3D12_BOX;
typedef struct { ID3D12Resource *res, *self, *ms; u32 w, h; } OffRT;
#define MAX_OFF_RTS 8
static struct { OffRT off_rt[MAX_OFF_RTS]; } s_d3d;
static LONG InterlockedIncrement(volatile LONG* p) { return ++*p; }
volatile int g_ps3_ab;
static int copies, regions; static D3D12_BOX last_box;
static void off_rt_self_capture_box(int slot, const D3D12_BOX* box)
{ (void)slot; copies++; if (box) { regions++; last_box = *box; } }
SOURCE
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)
int main(void)
{
    static ID3D12Resource res, self, self2;
    s_d3d.off_rt[1].res = &res; s_d3d.off_rt[1].self = &self;
    s_d3d.off_rt[1].w = 3440; s_d3d.off_rt[1].h = 1440;
    const float full[4] = {0, 0, 3440, 1440};
    const D3D12_RECT sc = {0, 0, 3440, 1440};
    const int share = getenv("RSX_SELF_EPOCH") == NULL;
    const int glass = self_can_share(0x01100000, 1);
    CHECK(glass && self_can_share(0x01100000, 0) && self_can_share(0, 1));
    /* three glass layers after one invalidate */
    self_capture_at(1, 7, full, &sc, glass, NULL); self_capture_at(1, 7, full, &sc, glass, NULL); self_capture_at(1, 7, full, &sc, glass, NULL);
    CHECK(copies == (share ? 1 : 3));
    CHECK(s_self_shared == (share ? 2 : 0));
    /* the next car invalidates first */
    copies = 0; self_capture_at(1, 8, full, &sc, glass, NULL); CHECK(copies == 1);
    /* a mip level drawn after the one above it: another viewport */
    const float lvl[4] = {0, 0, 1720, 720};
    copies = 0; self_capture_at(1, 8, lvl, &sc, glass, NULL); CHECK(copies == 1);
    /* another scissor */
    const D3D12_RECT msc = {0, 0, 1376, 341};
    copies = 0; self_capture_at(1, 8, lvl, &msc, glass, NULL); CHECK(copies == 1);
    /* the snapshot was re-created */
    s_d3d.off_rt[1].self = &self2;
    copies = 0; self_capture_at(1, 8, lvl, &msc, glass, NULL); CHECK(copies == 1);
    /* a new replay starts empty */
    memset(s_self_last, 0, sizeof s_self_last);
    copies = 0; self_capture_at(1, 8, lvl, &msc, glass, NULL); CHECK(copies == 1);
    /* whole-target copies unless the experiment is on */
    CHECK(regions == (getenv("RSX_SELF_SCISSOR") ? 4 : 0));
    if (getenv("RSX_SELF_SCISSOR")) {
        CHECK(last_box.right == 1376 && last_box.bottom == 341);
        const float off[4] = {4000, 0, 100, 100};
        copies = 0; self_capture_at(1, 9, off, &sc, glass, NULL); CHECK(copies == 0);   /* draws nothing */
    }
    /* TrackList: two filter quads ping-pong through one RT. Neither
     * consumes nor seeds a cached copy, even between compatible draws. */
    const int filter = self_can_share(0, 0);
    CHECK(!filter);
    const float blur[4] = {0, 0, 1136, 268};
    const D3D12_RECT clip = {0, 0, 1136, 268};
    copies = 0;
    self_capture_at(1, 42, blur, &clip, glass, NULL);
    self_capture_at(1, 42, blur, &clip, filter, NULL);
    self_capture_at(1, 42, blur, &clip, filter, NULL);
    self_capture_at(1, 42, blur, &clip, glass, NULL);
    CHECK(copies == 4);
    self_capture_at(1, 42, blur, &clip, glass, NULL);
    CHECK(copies == (share ? 4 : 5));
    /* RSX_SELF_BOX: a partial snapshot is always taken and never shared, and a whole one after it is too */
    { const D3D12_BOX part = {0, 256, 0, 136, 392, 1};
      copies = regions = 0;
      self_capture_at(1, 43, lvl, &sc, glass, &part); self_capture_at(1, 43, lvl, &sc, glass, &part);
      CHECK(copies == 2 && regions == 2 && last_box.top == 256 && last_box.bottom == 392);
      self_capture_at(1, 43, lvl, &sc, glass, NULL); CHECK(copies == 3);
      const LONG was = s_self_shared;
      self_capture_at(1, 43, lvl, &sc, glass, &part); CHECK(copies == (share ? 3 : 4) && s_self_shared == was + (share ? 1 : 0)); }
    /* RSX_SELF_FRESH: the mirrored car's lamp glass, the car itself, then its own glass after the same invalidate */
    { const int fresh = share && !(getenv("RSX_SELF_FRESH") && getenv("RSX_SELF_FRESH")[0] == '0');
      copies = 0;
      self_capture_at(1, 50, full, &sc, glass, NULL); self_capture_at(1, 50, full, &sc, glass, NULL);
      self_drawn(2); self_drawn(-1);                                                    /* another target, none */
      self_capture_at(1, 50, full, &sc, glass, NULL); CHECK(copies == (share ? 1 : 3));
      self_drawn(1); self_drawn(1); 
      copies = 0; { const LONG was = s_self_shared;   /* RSX_SELF_FAR: a distant car keeps the old one */
        self_capture_at(1, 50, full, &sc, glass | 2, NULL); CHECK(copies == (share ? 0 : 1) && s_self_shared == was + (share ? 1 : 0)); }
      copies = 0;
      self_capture_at(1, 50, full, &sc, glass, NULL); self_capture_at(1, 50, full, &sc, glass, NULL);
      CHECK(copies == (!share ? 2 : fresh ? 1 : 0));
      CHECK(!share || s_self_again == (fresh ? 1 : 0)); }
    printf("ok copies shared=%ld\n", (long)s_self_shared);
    return 0;
}
'''


def compiler():
    for c in ("clang", "gcc"):
        if shutil.which(c):
            return c
    llvm = Path(r"C:\Program Files\LLVM\bin\clang.exe")
    return str(llvm) if llvm.exists() else None


def test_rule():
    src = backend_text(RUNTIME)
    start = src.index("typedef struct { ID3D12Resource* res; u32 ep; float vp[4]; D3D12_RECT sc; u8 valid, stale; } SelfLast;")
    end = src.index("static void off_rt_self_capture_box(int slot, const D3D12_BOX* box)\n{", start)
    work = Path(tempfile.mkdtemp(prefix="self-share-", dir=ROOT / "scratch"))
    (work / "t.c").write_text(HARNESS.replace("SOURCE", src[start:end]), encoding="utf-8")
    cc = compiler()
    assert cc, "no C compiler found"
    exe = work / "t.exe"
    subprocess.run([cc, "-D_CRT_SECURE_NO_WARNINGS", str(work / "t.c"), "-o", str(exe)], check=True)
    for env in ({}, {"RSX_SELF_EPOCH": "0"}, {"RSX_SELF_SCISSOR": "1"}, {"RSX_SELF_FRESH": "0"}):
        r = subprocess.run([str(exe)], env={**os.environ, **env}, capture_output=True, text=True)
        assert r.returncode == 0, f"{env}: {r.stderr.strip()}"
    shutil.rmtree(work, ignore_errors=True)
    print("[PASS] shared glass layers, fresh track blur passes; new copy on any change; rollback and experiment")


def test_wiring():
    src = backend_text(RUNTIME)
    for e in ("RSX_SELF_EPOCH", "RSX_SELF_READ_ONLY", "RSX_SELF_RESOLVE", "RSX_SELF_SCISSOR", "RSX_SELF_TRACE", "RSX_SELF_FRESH", "RSX_SELF_FAR"):
        assert f'getenv("{e}")' in src, e
    assert "on = (e && e[0] == '1'); }" in src[src.index('getenv("RSX_SELF_SCISSOR")') - 120:][:200], \
        "the region copy must stay opt-in"
    assert "dr->inv_epoch = g_rsx_tex_inval;" in src
    cmds = (RUNTIME / "libs/video/rsx_commands.c").read_text(encoding="utf-8")
    inv = cmds[cmds.index("case NV4097_INVALIDATE_L2:"):][:200]
    assert "if (data & 1u) g_rsx_tex_inval++;" in inv
    rep = src[src.index("if (dr->tex_self && cur_rt >= 0) {"):][:2600]
    assert "self_can_share(dr->zeta_off, dr->blend)" in rep
    assert rep.count("dr->inv_epoch, _svp, &last_sc, share,") == 2 and rep.count("self_src_box(dr, ") == 2
    tail = src[src.index("if (dr->tex_self && cur_rt >= 0) {"):][:4200]
    assert "} else if (dr->cmask && !dr->zonly) {" in tail and "self_drawn(cur_rt); self_drawn(cur_m[0]);" in tail
    assert "want |= 1u << ((dr->self_tgt >> (2 * _u)) & 3u);" in rep
    assert "memset(s_self_last, 0, sizeof s_self_last);" in src
    cap = src[src.index("static void off_rt_self_capture_box(int slot, const D3D12_BOX* box)\n{"):][:2400]
    assert "ResolveSubresource(s_d3d.cmd_list, r->self, 0, r->ms, 0," in cap
    assert "r->ms_dirty = 0" not in cap, "a resolve into the snapshot must leave res out of date"
    print("[PASS] invalidate count recorded per draw; only read targets copied; direct resolve keeps res dirty")


if __name__ == "__main__":
    test_rule()
    test_wiring()
