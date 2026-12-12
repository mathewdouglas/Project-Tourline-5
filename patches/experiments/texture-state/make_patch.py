#!/usr/bin/env python3
"""Build the experimental RSX_TEX_UNIT_MEMO runtime patch.

Reads libs/video/rsx_d3d12_backend.c from a runtime tree (default
D:/pt5-release/rt-perf), applies the edits below to a copy in OUTDIR, copies
tex_unit_memo.h beside it as rsx_tex_unit_memo.h, and writes runtime.patch
(git-style, paths under libs/video/) next to this script. The runtime tree
itself is never written. The patch is not part of the production patch and is
applied by nobody automatically.

usage: make_patch.py OUTDIR [RUNTIME_DIR]
"""
import difflib
import os
import shutil
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = "libs/video/rsx_d3d12_backend.c"
HDR = "libs/video/rsx_tex_unit_memo.h"

DECLS = r'''
/* RSX_TEX_UNIT_MEMO (experimental, off by default; =1 on, =2 check mode):
 * per-unit reuse of this pre-pass's texture resolution within one frame. A
 * draw that misses RSX_SRV_SHARE resolves only the units whose record or
 * context changed since that unit last resolved; the rest replay the earlier
 * result (the same view written through srv_write_ex, the unit's tex_sc and
 * tex_mip bits, tex_rt, and its texture-scale constants). Kept results are
 * uploaded textures, null views and plain target views only; see
 * rsx_tex_unit_memo.h for the context, the exclusions and the sentinels that
 * refuse a resolution with other effects. The memo is emptied at every
 * pre-pass (slots used this frame are never evicted or re-uploaded, which is
 * what makes a kept upload result valid for the rest of the frame).
 * Check mode resolves every unit and compares a would-be hit with the kept
 * result, printing [tex-unit-memo] mismatches; a [tex-unit-memo] line every
 * 600 frames gives hits, misses, kept and refused. */
#include "rsx_tex_unit_memo.h"
_Static_assert(sizeof(((D3D12DrawRecord*)0)->tex[0]) <= TUM_REC_MAX, "texture record larger than the memo key");
static int tum_mode(void)
{
    static int m = -1;
    if (m < 0) { const char* e = getenv("RSX_TEX_UNIT_MEMO"); m = (!e || !e[0] || e[0] == '0') ? 0 : e[0] == '2' ? 2 : 1; }
    return m;
}
static TumMemo s_tum;
static u64 s_tum_pass, s_tum_cmp, s_tum_bad;
typedef struct {
    TumCtx ctx; u32 cube; int pend; TumFlags pre; const TumEntry* cmp;
    u16 dzs; u8 rtc; u32 dzw, dzr;
} TumDraw;
static void tum_draw_begin(TumDraw* t, const D3D12DrawRecord* dr)
{
    memset(&t->ctx, 0, sizeof t->ctx);
    t->ctx.frame = s_tum_pass; t->ctx.rtm_gen = s_rtm_gen; t->ctx.subvp_n = s_subvp_n;
    t->ctx.scr = (const void*)s_screen_copy; t->ctx.dep = (const void*)s_depth_copy;
    t->ctx.zs_gen = 0;   /* the depth-surface list is final before this loop */
    t->ctx.rt_off = dr->rt_off; memcpy(t->ctx.rt_mrt, dr->rt_mrt, sizeof t->ctx.rt_mrt);
    t->ctx.sten26 = dr->stencil & (1u << 26); t->ctx.has_cb = (u32)(dr->cb_slot < s_draw_cap);
    t->cube = cube_units16(dr_cube_mask(dr));
    t->pend = -1; t->cmp = NULL;
}
static void tum_write_ts(D3D12DrawRecord* dr, int u, const float* v)
{
    if (s_d3d.vp_fpcb_mapped && dr->cb_slot < s_draw_cap) {
        float* ts = (float*)((char*)s_d3d.vp_fpcb_mapped
            + ((u64)FR->parity * s_draw_cap + dr->cb_slot) * VP_FPCB_STRIDE);
        memcpy(&ts[u * 4], v, 4 * sizeof(float));
        s_ssh_cur_tsm |= (u8)(1u << u);
        memcpy(s_ssh_cur_ts[u], v, 4 * sizeof(float));
    }
}
/* A hit (mode 1): the kept result into this draw. */
static void tum_apply(D3D12DrawRecord* dr, u32 wslot, int u, const TumEntry* e)
{
    srv_write_ex(wslot, (ID3D12Resource*)e->view.res, (DXGI_FORMAT)e->view.fmt, e->view.map, e->view.cube);
    dr->tex_sc |= e->sc; dr->tex_mip |= e->mip; dr->tex_rt[u] = e->tex_rt;
    if (e->has_ts) tum_write_ts(dr, u, e->ts);
}
static void tum_flags(const D3D12DrawRecord* dr, TumFlags* f)
{
    f->tex_sc = dr->tex_sc; f->tex_dz = dr->tex_dz; f->tex_disp = dr->tex_disp; f->tex_mip = dr->tex_mip;
    f->tex_rtcube = dr->tex_rtcube; f->tex_self = dr->tex_self; f->dz_sel = dr->dz_sel; f->tex_shd = dr->tex_shd;
    f->self_tgt = dr->self_tgt; f->tsm = s_ssh_cur_tsm; f->dz_want = s_dz_want; f->dz_src = s_dz_src;
}
/* A unit about to resolve itself: sentinels in the single-assignment fields. */
static void tum_unit_begin(TumDraw* t, D3D12DrawRecord* dr, int u, const TumEntry* cmp)
{
    t->dzs = dr->dz_sel; t->rtc = dr->tex_rtcube; t->dzw = s_dz_want; t->dzr = s_dz_src;
    dr->dz_sel = (u16)TUM_SENT_U16; dr->tex_rtcube = (u8)TUM_SENT_U8;
    s_dz_want = TUM_SENT_U32; s_dz_src = TUM_SENT_U32;
    tum_flags(dr, &t->pre);
    t->pend = u; t->cmp = cmp;
}
static void tum_unit_end(TumDraw* t, D3D12DrawRecord* dr, u32 d, int mode)
{
    const int u = t->pend;
    t->pend = -1;
    TumFlags post; tum_flags(dr, &post);
    if (dr->dz_sel == (u16)TUM_SENT_U16) dr->dz_sel = t->dzs;
    if (dr->tex_rtcube == (u8)TUM_SENT_U8) dr->tex_rtcube = t->rtc;
    if (s_dz_want == TUM_SENT_U32) s_dz_want = t->dzw;
    if (s_dz_src == TUM_SENT_U32) s_dz_src = t->dzr;
    const u32 wslot = DRAW_SRV_BASE + d * RSX_TEX_UNITS + (u32)u;
    const SrvSlot* sc = &s_srvc[wslot - DRAW_SRV_BASE];
    TumView v; v.valid = sc->valid; v.res = (void*)sc->res; v.fmt = sc->fmt; v.map = sc->map; v.cube = sc->cube;
    void* excl[2 + SUBVP_SLOTS]; int ne = 0;
    excl[ne++] = (void*)s_screen_copy; excl[ne++] = (void*)s_depth_copy;
    for (int i = 0; i < s_subvp_n && i < SUBVP_SLOTS; i++) excl[ne++] = (void*)s_subvp[i].res;
    const TumEntry* cmp = t->cmp;
    TumEntry was; if (cmp) was = *cmp;   /* tum_keep overwrites the entry */
    const int kept = tum_keep(&s_tum, u, &t->ctx, (t->cube >> u) & 1u, &dr->tex[u], sizeof dr->tex[u],
                              &t->pre, &post, dr->tex_rt[u], s_ssh_cur_ts[u], &v, excl, ne);
    if (mode == 2 && cmp) {
        s_tum_cmp++;
        const TumEntry* now = &s_tum.e[u];
        const int bad = !kept || now->view.res != was.view.res || now->view.fmt != was.view.fmt ||
                        now->view.map != was.view.map || now->view.cube != was.view.cube ||
                        now->sc != was.sc || now->mip != was.mip || now->tex_rt != was.tex_rt ||
                        now->has_ts != was.has_ts || (was.has_ts && memcmp(now->ts, was.ts, sizeof was.ts));
        if (bad && s_tum_bad++ < 32)
            fprintf(stderr, "[tex-unit-memo] MISMATCH frame %llu draw %u unit %d raw 0x%X: %s%c",
                    (unsigned long long)s_d3d.frame_count, d, u, dr->tex[u].raw,
                    kept ? "result differs" : "resolution not keepable", 10);
    }
}
static void tum_report(void)
{
    static u64 last;
    if (s_d3d.frame_count - last < 600) return;
    last = s_d3d.frame_count;
    fprintf(stderr, "[tex-unit-memo] mode %d: hits %llu misses %llu kept %llu refused %llu; check compared %llu, mismatches %llu%c",
            tum_mode(), (unsigned long long)s_tum.hits, (unsigned long long)s_tum.misses,
            (unsigned long long)s_tum.kept, (unsigned long long)s_tum.refused,
            (unsigned long long)s_tum_cmp, (unsigned long long)s_tum_bad, 10);
    s_tum.hits = s_tum.misses = s_tum.kept = s_tum.refused = 0;
}
'''

EDITS = [
    # 1. declarations after the share helpers (they need srv_write_ex, s_srvc, s_ssh_cur_ts)
    ("/* After the unit loop: check mode compares a candidate with the owner; a\n * draw that resolved itself becomes the owner. */\n",
     DECLS.lstrip("\n") + "/* After the unit loop: check mode compares a candidate with the owner; a\n * draw that resolved itself becomes the owner. */\n"),
    # 2. empty the memo at every pre-pass
    ("    s_ssh.valid = 0;   /* RSX_SRV_SHARE: owners never cross frames */\n",
     "    s_ssh.valid = 0;   /* RSX_SRV_SHARE: owners never cross frames */\n"
     "    s_tum_pass++; tum_reset(&s_tum); if (tum_mode()) tum_report();   /* RSX_TEX_UNIT_MEMO */\n"),
    # 3. the unit loop head
    ("        s_ssh_cur_tsm = 0;\n"
     "        for (int _u = ssh_hit ? RSX_TEX_UNITS : 0; _u < RSX_TEX_UNITS; _u++) {\n"
     "            u32 wslot = DRAW_SRV_BASE + _d * RSX_TEX_UNITS + (u32)_u;\n"
     "            dr->tex_rt[_u] = -1;\n"
     "            if (s_srv_fast && !(s_fp_used & (1u << _u))) {\n"
     "                if (__builtin_expect(g_s2b_stepi_on, 0)) s2b_stepi_note_srv(1, 0, 0);\n"
     "                continue;\n"
     "            }\n",
     "        s_ssh_cur_tsm = 0;\n"
     "        /* RSX_TEX_UNIT_MEMO: not for a shared draw, without the SRV cache, or while a\n"
     "         * diagnostic watches one texture (s_duck_off). */\n"
     "        const int tum_m = (!ssh_hit && s_srvc && srvc_on() && !s_duck_off) ? tum_mode() : 0;\n"
     "        TumDraw tum_d; tum_d.pend = -1;\n"
     "        if (tum_m) tum_draw_begin(&tum_d, dr);\n"
     "        for (int _u = ssh_hit ? RSX_TEX_UNITS : 0; _u < RSX_TEX_UNITS; _u++) {\n"
     "            if (tum_d.pend >= 0) tum_unit_end(&tum_d, dr, _d, tum_m);\n"
     "            u32 wslot = DRAW_SRV_BASE + _d * RSX_TEX_UNITS + (u32)_u;\n"
     "            dr->tex_rt[_u] = -1;\n"
     "            if (s_srv_fast && !(s_fp_used & (1u << _u))) {\n"
     "                if (__builtin_expect(g_s2b_stepi_on, 0)) s2b_stepi_note_srv(1, 0, 0);\n"
     "                continue;\n"
     "            }\n"
     "            if (tum_m) {\n"
     "                const TumEntry* e = tum_lookup(&s_tum, _u, &tum_d.ctx, (tum_d.cube >> _u) & 1u,\n"
     "                                               &dr->tex[_u], sizeof dr->tex[_u]);\n"
     "                if (e && tum_m == 1) { tum_apply(dr, wslot, _u, e); continue; }\n"
     "                tum_unit_begin(&tum_d, dr, _u, e);\n"
     "            }\n"),
    # 4. after the loop
    ("        if (ssh_mode) { srv_share_after(dr, _d, ssh_mask, ssh_hit, ssh_cand); srv_share_snap_state(); }\n",
     "        if (tum_d.pend >= 0) tum_unit_end(&tum_d, dr, _d, tum_m);   /* RSX_TEX_UNIT_MEMO */\n"
     "        if (ssh_mode) { srv_share_after(dr, _d, ssh_mask, ssh_hit, ssh_cand); srv_share_snap_state(); }\n"),
]


def main(argv):
    if len(argv) < 2:
        print(__doc__)
        return 2
    out = argv[1]
    rt = argv[2] if len(argv) > 2 else r"D:/pt5-release/rt-perf"
    raw = open(os.path.join(rt, SRC), "rb").read()
    crlf = b"\r\n" in raw[:4096]
    text = raw.decode("utf-8").replace("\r\n", "\n")
    new = text
    for old, rep in EDITS:
        if new.count(old) != 1:
            print("edit anchor not found exactly once:\n" + old[:200])
            return 1
        new = new.replace(old, rep)
    os.makedirs(os.path.join(out, "libs", "video"), exist_ok=True)
    nl = "\r\n" if crlf else "\n"
    with open(os.path.join(out, SRC), "wb") as f:
        f.write(new.replace("\n", nl).encode("utf-8"))
    hdr = open(os.path.join(HERE, "tex_unit_memo.h"), "rb").read().decode("utf-8").replace("\r\n", "\n")
    with open(os.path.join(out, HDR), "wb") as f:
        f.write(hdr.encode("utf-8"))
    # git-style patch (LF; the backend's own line endings are restored by git apply on CRLF files only
    # if the patch carries them, so emit the backend hunks with its line endings)
    a = text.splitlines(keepends=True)
    b = new.splitlines(keepends=True)
    d1 = difflib.unified_diff(a, b, "a/" + SRC, "b/" + SRC, n=3)
    d2 = difflib.unified_diff([], hdr.splitlines(keepends=True), "/dev/null", "b/" + HDR, n=3)
    body1 = "".join(d1)
    if crlf:
        body1 = "".join(l if l.startswith(("---", "+++", "@@")) else l.replace("\n", "\r\n")
                        for l in body1.splitlines(keepends=True))
    with open(os.path.join(HERE, "runtime.patch"), "wb") as f:
        f.write(("diff --git a/%s b/%s\n" % (SRC, SRC)).encode())
        f.write(body1.encode("utf-8"))
        f.write(("diff --git a/%s b/%s\nnew file mode 100644\n" % (HDR, HDR)).encode())
        f.write("".join(d2).encode("utf-8"))
    print("wrote", os.path.join(out, SRC), "and runtime.patch")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
