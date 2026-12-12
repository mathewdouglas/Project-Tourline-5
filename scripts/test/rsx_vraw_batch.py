"""Differential test for RSX_VRAW_BATCH. Uses real ring placement and copy
routines with synthetic guest pages and upload memory, without a GPU.
Set PS3RECOMP_DIR to a patched runtime.
"""
import os
from pathlib import Path
import subprocess
import tempfile

from w4_drawrec import find_clang_cl

ROOT = Path(__file__).resolve().parents[2]
RT = Path(os.environ.get("PS3RECOMP_DIR", ROOT.parent / "ps3recomp-tourline5"))

HARNESS = r"""
#include <stdint.h>
#include <stdlib.h>
#include <assert.h>
#include <string.h>
#include <stdio.h>
typedef uint8_t u8;
typedef uint32_t u32;
typedef uint64_t u64;
#define VRAW_BYTES 4096u
#define PAGE 0x100000u
static u8 heap[2*VRAW_BYTES+16], guest[3*PAGE], expected[2*VRAW_BYTES];
u8* vm_base = guest;
static u8* s_vraw_mapped = heap;
static u32 s_vraw_off, s_gf_age, s_gf_region, g_rsx_sema_epoch;
static u32 s_vs_gfext, s_vs_gfextb, s_vs_gfnew, s_vs_gfnewb, s_vs_gfstride, s_vs_gfreuse;
static int s_gf_tail, fail_page, fail_alloc;
static struct { int parity; } frame;
#define FR (&frame)
static const char *batch, *floatin;
static const char* env(const char* key) {
    if (!strcmp(key,"RSX_VRAW_BATCH")) return batch;
    if (!strcmp(key,"RSX_VTXGPU_FLOATIN")) return floatin;
    return NULL;
}
#define getenv env
static void* alloc_pair(size_t n, size_t size) { return fail_alloc ? NULL : calloc(n,size); }
#define calloc alloc_pair
static u32 cellGcmResolveLocated(int local, u32 off) {
    if (off == 0) return local ? PAGE : 2*PAGE;
    return off == PAGE && !fail_page ? 0 : ~0u;
}
static int g_ps3_w4_pub_shadow_open = 1;
static unsigned copies, hits;
static void copy_note(u32 loc, u32 src, u32 n, const u8* p) {
    copies++;
    for (u32 i=0; i<n; i++) {
        u32 base = cellGcmResolveLocated(!loc, (src+i)&~(PAGE-1));
        assert(p[i] == guest[base+((src+i)&(PAGE-1))]);
    }
}
static void hit_note(u32 loc,u32 src,u32 n) { hits++; assert(n<VRAW_BYTES); }
static struct {
    void (*on_vtx_copy)(u32,u32,u32,const u8*);
    void (*on_vtx_cache_hit)(u32,u32,u32);
} g_ps3_w4_pub_shadow = {copy_note,hit_note};
/* PRODUCTION */

static void reset(int parity) {
    frame.parity=parity;
    s_vraw_off=0;
    s_gf_tail=-1;
    memset(s_gf_reg,0,sizeof s_gf_reg);
}
static void run(int deferred, u32 align) {
    batch=deferred ? "1" : "0";
    vraw_mirror_init();
    assert(!!s_vraw_alt == deferred);
    memset(heap,0xa5,sizeof heap);
    u32 end[2];
    for (int p=0;p<2;p++) {
        reset(p);
        memset(guest,0x21+p,sizeof guest);
        u32 lo=PAGE-72+align;
        GfStream t={16,1,lo,lo+16};
        GfPlace first, cur;
        assert(gf_ring_place(&t,0,5,&first) && !first.reused);
        assert(gf_ring_place(&t,2,4,&cur) && cur.reused);
        assert(gf_ring_place(&t,4,9,&cur) && cur.reused && cur.region==first.region);
        assert(gf_ring_place(&t,10,12,&cur) && cur.reused);
        guest[40]^=1;
        assert(gf_ring_place(&t,6,8,&cur) && !cur.reused);
        /* Same key with a conflicting layout must miss even with equal bytes. */
        reset(p);
        assert(gf_ring_place(&t,0,12,&first));
        s_gf_reg[s_gf_tail].stride++;
        assert(gf_ring_place(&t,0,12,&cur) && !cur.reused);
        t.hi=lo+8;
        assert(gf_ring_place(&t,1,3,&cur) && !cur.reused);
        assert(gf_ring_place(&t,4,6,&cur) && !cur.reused);
        u32 saved=s_vraw_off;
        assert(!gf_ring_place(&t,0,300,&cur) && s_vraw_off==saved);
        fail_page=1;
        t.loc=0;
        assert(!gf_ring_place(&t,0,8,&cur) && s_vraw_off==saved);
        fail_page=0;
        assert(gf_ring_place(&t,0,8,&cur) && !cur.reused);
        end[p]=s_vraw_off;
        if (deferred) {
            for (u32 i=0;i<sizeof heap;i++) assert(heap[i]==0xa5);
        } else memcpy(expected+p*VRAW_BYTES,heap+p*VRAW_BYTES,VRAW_BYTES);
    }
    /* Both frames are already recorded and guest bytes have changed. */
    memset(guest,0xee,sizeof guest);
    reset(0);
    for (int p=1;p>=0;p--) {
        vraw_flush(p,0);
        vraw_flush(p,end[p]);
        for (u32 i=0;i<VRAW_BYTES;i++) {
            u32 at=p*VRAW_BYTES+i;
            if (expected[at]!=0xa5 || i>=end[p]) assert(heap[at]==expected[at]);
        }
    }
    for (u32 i=2*VRAW_BYTES;i<sizeof heap;i++) assert(heap[i]==0xa5);
    free(s_vraw_mirror);
}
int main(void) {
    for (u32 i=0;i<4;i++) {run(0,i); run(1,i);}
    assert(copies && hits);
    batch="1"; floatin="2"; vraw_mirror_init(); assert(!s_vraw_alt); free(s_vraw_mirror);
    floatin=NULL; fail_alloc=1; vraw_mirror_init(); assert(!s_vraw_alt && s_vraw_mirror); free(s_vraw_mirror);
    puts("PASS parity, live comparison, extension, collision, padding, page failure and fallback");
}
"""


def main():
    code = (RT / "libs/video/rsx_d3d12_backend.c").read_text(encoding="utf-8")

    def section(start, end):
        i = code.index(start)
        return code[i:code.index(end, i)]

    parts = [
        section("static u8* s_vraw_mirror;", "extern u32 g_rsx_sema_epoch"),
        section("typedef struct { int valid; u32 key, dst", "/* Cross-frame vertex cache"),
        section("typedef struct { u32 S, loc, lo, hi;", "} GfPlace;") + "} GfPlace;",
        section("static int vraw_copy(", "/* RSX_VTXCACHE_WRITE_WATCH"),
        section("static int vraw_put(", "/* Copies the raw bytes"),
        section("static int gf_ring_place(", "static int vgpu_finish_impl("),
    ]
    with tempfile.TemporaryDirectory() as td:
        src = Path(td) / "raw.c"
        exe = src.with_suffix(".exe")
        src.write_text(HARNESS.replace("/* PRODUCTION */", "\n".join(parts)), encoding="utf-8")
        subprocess.run([find_clang_cl(), "/nologo", "/O2", "/std:c17", str(src),
                        f"/Fe:{exe}"], cwd=td, check=True)
        subprocess.run([str(exe)], cwd=td, check=True)


if __name__ == "__main__":
    main()
