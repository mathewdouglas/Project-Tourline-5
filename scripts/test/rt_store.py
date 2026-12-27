"""The ray tracer's store of meshes (rsx_rt_mesh.h, RSX_RT_STORE), on its own: random meshes in and out.
No two may share room, all must be found again, none that the picture uses may go, and the list of measured
meshes must stay whole. Usage: python scripts/test/rt_store.py [runtime]"""
import os, pathlib, shutil, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
rt = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else os.environ.get("PS3RECOMP_DIR") or ROOT / "scratch/runtime")
text = (rt / "libs/video/rsx_rt_mesh.h").read_text(encoding="utf-8")
part = text[text.index("static u32* rtm_bucket("):text.index("static void rtm_geometry(")]
mesh = text[text.index("typedef struct { u64 key, va; u32 noff"):text.index("typedef struct { u32 noff, mat")]
SRC = r"""
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef unsigned int u32; typedef unsigned long long u64; typedef unsigned char u8;
#define RTM_SLOTS 16384u
#define RTM_POOL_TRIS (1024u * 1024u)
#define RTM_BLAS_BYTES (112ull * 1024 * 1024)
static int store = 1;
static int rt_env_int(const char* n, int d) { (void)n; (void)d; return store; }
""" + mesh + r"""
static struct { RtmMesh mesh[RTM_SLOTS]; u32 nmesh, pool_tris, frame, flushes; u64 pool_bytes;
  u64 b_at; u32 t_at, q[RTM_SLOTS], q0, hash[RTM_SLOTS], spare, top; u32 nkeep, keep_slot[RTM_SLOTS]; float kb[6][RTM_SLOTS + 4u]; } s_rtm;
""" + part + r"""
static u64 rs = 88172645463325252ull; static u32 rnd(u32 n) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return (u32)((rs >> 20) % n); }
#define BAD(...) do { printf(__VA_ARGS__); printf(" (frame %u)\n", s_rtm.frame); return 1; } while (0)
static u8 tri[RTM_POOL_TRIS]; static u8 blk[RTM_BLAS_BYTES / 256];
static int check(void)
{
    u32 n = 0, k = 0, t = 0; u64 b = 0;
    memset(tri, 0, sizeof tri); memset(blk, 0, sizeof blk);
    for (u32 s = 0; s < RTM_SLOTS; s++) {
        RtmMesh* m = &s_rtm.mesh[s];
        if (!m->key) continue;
        n++; t += m->tris; b += m->bytes;
        if (rtm_find(m->key) != m) BAD("mesh %u is not found", s);
        if (m->noff + m->tris > RTM_POOL_TRIS || m->at + m->bytes > RTM_BLAS_BYTES) BAD("mesh %u ends outside", s);
        for (u32 i = 0; i < m->tris; i++) if (tri[m->noff + i]++) BAD("two meshes share triangle %u", m->noff + i);
        for (u64 i = m->at / 256; i < (m->at + m->bytes) / 256; i++) if (blk[i]++) BAD("two meshes share block %llu", i);
        if (m->keep) { k++; if (m->keep > s_rtm.nkeep || s_rtm.keep_slot[m->keep - 1u] != s || s_rtm.kb[3][m->keep - 1u] != (float)(m->key & 0xFFFFu)) BAD("mesh %u has another's box", s); }
    }
    if (n != s_rtm.nmesh || k != s_rtm.nkeep || t != s_rtm.pool_tris || b != s_rtm.pool_bytes) BAD("counts: %u of %u meshes, %u of %u measured", n, s_rtm.nmesh, k, s_rtm.nkeep);
    return 0;
}
int main(void)
{
    static u64 live[3000]; static u32 size[3000]; u64 next = 1; u32 built = 0, waited = 0, back = 0;
    for (int round = 0; round < 6; round++) {
        const u32 nl = 200u + rnd(1500), big = 200u + rnd(round & 1 ? 200 : 900);
        for (u32 i = 0; i < nl; i++) { live[i] = next++ * 0x9E3779B97F4A7C15ull; size[i] = 1u + rnd(big); }
        for (int f = 0; f < 700; f++) {
            u64 at; u32 first; static RtmMesh* used[3000]; u32 nu = 0;
            s_rtm.frame++;
            rtm_room(4ull << 20, 32u << 10, &at, &first);
            for (u32 c = rnd(20); c; c--) { const u32 i = rnd(nl); live[i] = next++ * 0x9E3779B97F4A7C15ull; size[i] = 1u + rnd(big); }
            for (u32 i = 0; i < nl; i++) {
                RtmMesh* m = rtm_find(live[i]);
                if (!m) {
                    const u64 bytes = ((u64)size[i] * (60u + (u32)(live[i] >> 60)) + 1024u + 255u) & ~255ull;
                    if (!rtm_room(bytes, size[i], &at, &first)) { waited++; continue; }
                    m = rtm_add(live[i], at, bytes, first, size[i]); built++;
                    if (!rnd(3)) { s_rtm.kb[3][s_rtm.nkeep] = (float)(m->key & 0xFFFFu); s_rtm.keep_slot[s_rtm.nkeep++] = (u32)(m - s_rtm.mesh); m->keep = s_rtm.nkeep; }
                }
                m->frame = s_rtm.frame; used[nu++] = m;
            }
            for (u32 i = 0; i < nu; i++) if (used[i]->frame != s_rtm.frame) BAD("a mesh in use went");
            if (!(f % 50) && check()) return 1;
            if (f > 20 && nu < nl) back++;
        }
        printf("round %d: %u parts, up to %u triangles: %u kept, %u K triangles, %llu MB\n", round, nl, big, s_rtm.nmesh, s_rtm.pool_tris >> 10, s_rtm.pool_bytes >> 20);
    }
    printf("%u built, %u waited, %u pictures without all of them, emptied %u times\n", built, waited, back, s_rtm.flushes);
    return 0;
}
"""
clang = shutil.which("clang") or r"C:\Program Files\LLVM\bin\clang.exe"
with tempfile.TemporaryDirectory() as d:
    c = pathlib.Path(d, "s.c"); c.write_text(SRC); exe = pathlib.Path(d, "s.exe")
    subprocess.run([clang, "-O2", "-Wno-everything", "-o", str(exe), str(c)], check=True)
    r = subprocess.run([str(exe)], capture_output=True, text=True)
print(r.stdout, end="")
print("PASS" if r.returncode == 0 else f"FAIL ({r.returncode})")
sys.exit(r.returncode != 0)
