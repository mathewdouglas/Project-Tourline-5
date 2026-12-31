"""Offline parity and hazard test for RSX_SRV_TABLE_POOL and RSX_VP_CB_TEX_CACHE.

Compiles the production srv_pool_* code (d3d12/replay.inc) and tex_cb_cache_*
code (d3d12/targets.inc) from the runtime's D3D12 backend. Verifies:
1. Content-addressed SRV table hits/misses write exact descriptors into
   SRV_POOL_BASE..SRV_POOL_BASE + SRV_POOL_N * 16.
2. RSX_FRAMES_IN_FLIGHT=2 safety: no descriptor slot used on frame F is ever
   overwritten before frame F + 2, even across s_tex_evict_gen bumps.
3. Backward-shift hash-table deletion (srv_pool_ht_remove) preserves every
   live entry under heavy eviction churn (> SRV_POOL_N unique keys).
4. Graceful fallback (-1) when all candidate slots are in-flight, and
   srv_pool_mode() == 0 when s_draw_cap overlaps the pool tail.
5. Lazy dirty-mask tex_cb_cache_sync() matches direct 16-unit recomputation
   bit-for-bit across randomized bind/draw sequences.

Set PS3RECOMP_DIR to the runtime (default ../ps3recomp-tourline5).
"""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "diag"))
from clang_env import find_clang_cl
from backend_text import backend_text

ROOT = Path(__file__).resolve().parents[2]
RT = Path(os.environ.get("PS3RECOMP_DIR", ROOT.parent / "ps3recomp-tourline5"))

SOURCE = r"""
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef uint32_t u32;
typedef uint16_t u16;
typedef uint8_t  u8;
typedef uint64_t u64;
typedef int      DXGI_FORMAT;
typedef struct FakeRes { u32 id; } ID3D12Resource;

#define RSX_TEX_UNITS 16u
#define MAX_DRAWS     12288u
#define DRAW_SRV_BASE 1024u
#define SRV_POOL_N    2048u
#define SRV_POOL_BASE (DRAW_SRV_BASE + (MAX_DRAWS - SRV_POOL_N) * RSX_TEX_UNITS)

static const char* s_env_pool = NULL;
static const char* s_env_tcb = NULL;
static char* test_getenv(const char* n)
{
    if (!strcmp(n, "RSX_SRV_TABLE_POOL")) return (char*)s_env_pool;
    if (!strcmp(n, "RSX_VP_CB_TEX_CACHE")) return (char*)s_env_tcb;
    return NULL;
}
#define getenv test_getenv

static int ab_switch_parse(const char* e, int def)
{
    if (!e || !*e) return def;
    if (e[0] == '0') return 0;
    if (e[0] == '2') return 2;
    return 1;
}
static int ab_switch_eval(int cfg) { return cfg; }

typedef struct {
    u32 fmt, ctrl1, w, h, depth;
    u8  set, cube;
} CurTex;

static struct {
    u64 frame_count;
    CurTex cur_texs[RSX_TEX_UNITS];
} s_d3d;

static u32 s_draw_cap = 6144u;
static u32 s_tex_evict_gen = 1u;
static u64 s_srv_pool_hits, s_srv_pool_misses, s_srv_pool_fallback, s_srv_pool_bad;

/* Shadow descriptor heap for SRV_POOL_BASE .. SRV_POOL_BASE + SRV_POOL_N * 16 */
typedef struct {
    ID3D12Resource* res;
    u32 fmt, map, res_dxgi;
    u16 levels;
    u8  cube, is_3d, written;
    u64 last_gpu_frame;
} ShadowDesc;

static ShadowDesc s_shadow[SRV_POOL_N * RSX_TEX_UNITS];
static u64 s_desc_writes = 0;
static u64 s_hazard_violations = 0;

static void srv_write_ex_desc(u32 slot, ID3D12Resource* res, DXGI_FORMAT fmt,
                              u32 map, int cube, u16 levels, int is_3d,
                              DXGI_FORMAT res_dxgi)
{
    if (slot < SRV_POOL_BASE || slot >= SRV_POOL_BASE + SRV_POOL_N * RSX_TEX_UNITS) {
        fprintf(stderr, "FAIL out-of-bounds descriptor slot %u\n", slot);
        exit(1);
    }
    const u32 off = slot - SRV_POOL_BASE;
    ShadowDesc* d = &s_shadow[off];
    if (d->written && s_d3d.frame_count < d->last_gpu_frame + 2u) {
        s_hazard_violations++;
        if (s_hazard_violations <= 8)
            fprintf(stderr, "FAIL FIF=2 hazard at pool slot %u unit %u: used frame %llu overwritten frame %llu\n",
                    off / RSX_TEX_UNITS, off % RSX_TEX_UNITS,
                    (unsigned long long)d->last_gpu_frame, (unsigned long long)s_d3d.frame_count);
    }
    d->res = res;
    d->fmt = (u32)fmt;
    d->map = map;
    d->res_dxgi = (u32)res_dxgi;
    d->levels = levels;
    d->cube = (u8)cube;
    d->is_3d = (u8)is_3d;
    d->written = 1;
    d->last_gpu_frame = s_d3d.frame_count;
    s_desc_writes++;
}

static void rsx_texture_component_remap(u32 ctrl1, u32 fmt, u8 map[4])
{
    (void)fmt;
    /* Simplified deterministic remap matching the 0..5 channel encoding. */
    for (u32 a = 0; a < 4; a++) {
        u32 sel = (ctrl1 >> (a * 2u)) & 3u;
        u32 ctl = (ctrl1 >> (8u + a * 2u)) & 3u;
        if (ctl == 0u) map[a] = 4u;        /* zero */
        else if (ctl == 1u) map[a] = 5u;   /* one */
        else map[a] = (u8)sel;
    }
}

/* PROD_POOL */
/* PROD_TEX_CB */

static u64 s_rng = 0x123456789ABCDEF0ull;
static u32 rnd32(void)
{
    s_rng = s_rng * 6364136223846793005ull + 1442695040888963407ull;
    return (u32)(s_rng >> 32);
}

static ID3D12Resource s_fake_res[512];

static void make_key(u32 id, u32* out_mask, PoolUnit pu[RSX_TEX_UNITS])
{
    memset(pu, 0, sizeof(PoolUnit) * RSX_TEX_UNITS);
    u32 mask = ((id * 2654435761u) & 0xFFFFu);
    if (!mask) mask = 1u;
    *out_mask = mask;
    for (u32 m = mask; m; m &= m - 1u) {
        int u = __builtin_ctz(m);
        u32 h = (id + 1u) * 16777619u ^ ((u32)u * 2246822519u);
        pu[u].res = (h & 15u) == 0 ? NULL : &s_fake_res[h & 511u];
        pu[u].fmt = 28u + (h & 7u);
        pu[u].map = 0x1688u + ((h >> 4) & 0xFFu);
        pu[u].cube = (u8)((h >> 12) & 1u);
        pu[u].levels = (u16)(1u + ((h >> 13) & 7u));
        pu[u].is_3d = (u8)((h >> 16) & 1u);
        pu[u].res_dxgi = pu[u].fmt;
    }
}

static void mark_gpu_use(int slot, u32 mask)
{
    const u32 base = (u32)slot * RSX_TEX_UNITS;
    for (u32 m = mask; m; m &= m - 1u) {
        int u = __builtin_ctz(m);
        s_shadow[base + (u32)u].last_gpu_frame = s_d3d.frame_count;
    }
}

static void check_slot_exact(int slot, u32 mask, const PoolUnit pu[RSX_TEX_UNITS])
{
    const u32 base = (u32)slot * RSX_TEX_UNITS;
    for (u32 m = mask; m; m &= m - 1u) {
        int u = __builtin_ctz(m);
        const ShadowDesc* d = &s_shadow[base + (u32)u];
        if (!d->written || d->res != pu[u].res || d->fmt != pu[u].fmt ||
            d->map != pu[u].map || d->cube != pu[u].cube) {
            fprintf(stderr, "FAIL descriptor mismatch at slot %d unit %d\n", slot, u);
            exit(1);
        }
    }
}

static void verify_ht_integrity(void)
{
    u8 seen[SRV_POOL_N];
    memset(seen, 0, sizeof seen);
    u32 ht_count = 0;
    for (u32 i = 0; i < SRV_POOL_HT; i++) {
        u16 s1 = s_srv_pool_ht[i];
        if (!s1) continue;
        if (s1 > SRV_POOL_N) { fprintf(stderr, "FAIL HT bad s1=%u\n", s1); exit(1); }
        if (seen[s1 - 1u]) { fprintf(stderr, "FAIL HT duplicate slot %u\n", s1 - 1u); exit(1); }
        seen[s1 - 1u] = 1;
        ht_count++;
        const SrvPoolEnt* e = &s_srv_pool[s1 - 1u];
        if (e->evict_gen != s_tex_evict_gen || !e->mask) {
            fprintf(stderr, "FAIL HT points to dead/stale slot %u\n", s1 - 1u);
            exit(1);
        }
        /* Must be reachable by linear probing from its home bucket (proves backward-shift delete works). */
        u32 idx = (u32)e->hash & (SRV_POOL_HT - 1u);
        int found = 0;
        for (u32 p = 0; p < SRV_POOL_HT; p++, idx = (idx + 1u) & (SRV_POOL_HT - 1u)) {
            if (!s_srv_pool_ht[idx]) break;
            if (s_srv_pool_ht[idx] == s1) { found = 1; break; }
        }
        if (!found) {
            fprintf(stderr, "FAIL HT orphan entry slot %u (broken backward-shift chain)\n", s1 - 1u);
            exit(1);
        }
    }
    /* Every live pool entry with current evict_gen must be in HT. */
    u32 live = 0;
    for (u32 i = 0; i < SRV_POOL_N; i++) {
        if (s_srv_pool[i].evict_gen == s_tex_evict_gen && s_srv_pool[i].mask) {
            live++;
            if (!seen[i]) {
                fprintf(stderr, "FAIL live pool slot %u missing from HT\n", i);
                exit(1);
            }
        }
    }
    if (live != ht_count) {
        fprintf(stderr, "FAIL live=%u != ht_count=%u\n", live, ht_count);
        exit(1);
    }
}

static void test_srv_pool(void)
{
    /* 1. Draw cap guard. */
    s_draw_cap = MAX_DRAWS - SRV_POOL_N + 1u;
    if (srv_pool_mode() != 0) { fprintf(stderr, "FAIL s_draw_cap overlap guard\n"); exit(1); }
    s_draw_cap = 6144u;
    if (srv_pool_mode() != 1) { fprintf(stderr, "FAIL default srv_pool_mode != 1\n"); exit(1); }

    /* 2. Steady-state hits, misses, eviction churn, and evict_gen bumps under FIF=2. */
    for (u64 f = 1; f <= 300; f++) {
        s_d3d.frame_count = f;
        if (f == 40 || f == 120 || f == 121 || f == 220) {
            /* Bump evict_gen including on consecutive frames (f=120, 121) to stress FIF=2 guard! */
            s_tex_evict_gen++;
        }
        const u32 draws = 350u;
        const u32 base_id = (u32)((f / 10u) * 280u); /* slides working set > SRV_POOL_N */
        for (u32 d = 0; d < draws; d++) {
            u32 id = (d < 250u) ? (base_id + (d % 180u)) : (rnd32() % 5000u);
            u32 mask; PoolUnit pu[RSX_TEX_UNITS];
            make_key(id, &mask, pu);
            int sl = srv_pool_get_or_create(mask, pu, 1);
            if (sl >= 0) {
                check_slot_exact(sl, mask, pu);
                mark_gpu_use(sl, mask);
            }
        }
        if ((f % 15u) == 0) verify_ht_integrity();
    }
    verify_ht_integrity();

    /* 3. Saturation test: fill all 2048 slots in a single frame, then request more in the same
     *    and next frame -> MUST fall back (-1) and NEVER overwrite any in-flight slot. */
    s_d3d.frame_count = 400;
    s_tex_evict_gen++;
    u64 fb_before = s_srv_pool_fallback;
    for (u32 i = 0; i < SRV_POOL_N + 256u; i++) {
        u32 mask; PoolUnit pu[RSX_TEX_UNITS];
        make_key(100000u + i, &mask, pu);
        int sl = srv_pool_get_or_create(mask, pu, 0);
        if (sl >= 0) { check_slot_exact(sl, mask, pu); mark_gpu_use(sl, mask); }
    }
    s_d3d.frame_count = 401; /* FIF=2: frame 400 slots are STILL in flight! */
    s_tex_evict_gen++;       /* Even with an evict_gen bump, frame 400 slots MUST NOT be overwritten! */
    for (u32 i = 0; i < 64u; i++) {
        u32 mask; PoolUnit pu[RSX_TEX_UNITS];
        make_key(200000u + i, &mask, pu);
        int sl = srv_pool_get_or_create(mask, pu, 0);
        if (sl >= 0) {
            fprintf(stderr, "FAIL allocated slot %d while all 2048 slots were used on frame 400 (now 401)\n", sl);
            exit(1);
        }
    }
    if (s_srv_pool_fallback <= fb_before) {
        fprintf(stderr, "FAIL expected saturation fallback\n");
        exit(1);
    }
    /* Frame 402: frame 400 is now retired (402 >= 400 + 2), so allocation MUST succeed again. */
    s_d3d.frame_count = 402;
    {
        u32 mask; PoolUnit pu[RSX_TEX_UNITS];
        make_key(300000u, &mask, pu);
        int sl = srv_pool_get_or_create(mask, pu, 0);
        if (sl < 0) { fprintf(stderr, "FAIL failed to reclaim slot at frame 402\n"); exit(1); }
        check_slot_exact(sl, mask, pu);
    }

    if (s_hazard_violations || s_srv_pool_bad) {
        fprintf(stderr, "FAIL hazards=%llu bad=%llu\n",
                (unsigned long long)s_hazard_violations, (unsigned long long)s_srv_pool_bad);
        exit(1);
    }
    if (s_srv_pool_hits < 50000u || s_srv_pool_misses < 2000u) {
        fprintf(stderr, "FAIL low coverage hits=%llu misses=%llu\n",
                (unsigned long long)s_srv_pool_hits, (unsigned long long)s_srv_pool_misses);
        exit(1);
    }
    printf("PASS srv_pool: hits=%llu misses=%llu fallback=%llu desc_writes=%llu hazards=0 bad=0\n",
           (unsigned long long)s_srv_pool_hits, (unsigned long long)s_srv_pool_misses,
           (unsigned long long)s_srv_pool_fallback, (unsigned long long)s_desc_writes);
}

static void test_tex_cb_cache(void)
{
    static const u32 kFmts[] = {
        0x81, 0x85, 0x86, 0x8B, 0x90, 0x92, 0x94, 0x95, 0x9A, 0x9B, 0x9C, 0x9F,
        0xC1, 0xC5, 0xCB, 0xDA /* unnormalized 0x40 variants */
    };
    memset(s_d3d.cur_texs, 0, sizeof s_d3d.cur_texs);
    s_tex_cb_dirty = 0xFFFFu;
    u64 checks = 0;
    for (u32 step = 0; step < 20000u; step++) {
        u32 n_binds = rnd32() % 5u; /* 0..4 binds between draws */
        for (u32 b = 0; b < n_binds; b++) {
            u32 u = rnd32() % RSX_TEX_UNITS;
            CurTex* t = &s_d3d.cur_texs[u];
            t->set = (u8)((rnd32() % 6u) != 0u);
            t->fmt = kFmts[rnd32() % (sizeof kFmts / sizeof kFmts[0])];
            t->ctrl1 = rnd32();
            t->w = (rnd32() % 16u == 0u) ? 0u : (1u << (rnd32() % 11u));
            t->h = (rnd32() % 16u == 0u) ? 0u : (1u << (rnd32() % 11u));
            t->depth = (rnd32() % 12u == 0u) ? 4u : 0u;
            t->cube = (u8)((rnd32() % 10u) == 0u);
            tex_cb_cache_mark_dirty(u);
        }
        tex_cb_cache_sync();

        /* Direct reference recomputation (matches targets.inc else branch). */
        float exp_ref[RSX_TEX_UNITS];
        float hi_ref[(RSX_TEX_UNITS - 4u) * 2u];
        float ts_ref[16];
        for (u32 u = 0; u < RSX_TEX_UNITS; u++) {
            u32 mask = 0;
            if (s_d3d.cur_texs[u].set) {
                const u32 fmt = s_d3d.cur_texs[u].fmt & 0x9Fu;
                u32 lanes = 15u;
                if (fmt == 0x9A || fmt == 0x9B || fmt == 0x9C || fmt == 0x9F) lanes = 0;
                else if (fmt == 0x81 || fmt == 0x90 || fmt == 0x92 || fmt == 0x94) lanes = 1u;
                else if (fmt == 0x8B || fmt == 0x95) lanes = 3u;
                u8 map[4];
                rsx_texture_component_remap(s_d3d.cur_texs[u].ctrl1, fmt, map);
                for (u32 a = 0; a < 4; a++)
                    if (map[a] < 4 && (lanes & (1u << map[a])))
                        mask |= 1u << ((a + 3) & 3u);
            }
            exp_ref[u] = (float)mask;
        }
        for (u32 u = 4; u < RSX_TEX_UNITS; u++) {
            u32 at = (u - 4u) * 2u;
            int un = s_d3d.cur_texs[u].set && !s_d3d.cur_texs[u].depth && !s_d3d.cur_texs[u].cube && (s_d3d.cur_texs[u].fmt & 0x40u);
            hi_ref[at] = un && s_d3d.cur_texs[u].w ? 1.0f / (float)s_d3d.cur_texs[u].w : 1.0f;
            hi_ref[at + 1] = un && s_d3d.cur_texs[u].h ? 1.0f / (float)s_d3d.cur_texs[u].h : 1.0f;
        }
        for (u32 u = 0; u < 4; u++) {
            float sx = 1.0f, sy = 1.0f;
            if (s_d3d.cur_texs[u].set && (s_d3d.cur_texs[u].fmt & 0x40u) &&
                s_d3d.cur_texs[u].w && s_d3d.cur_texs[u].h) {
                sx = 1.0f / (float)s_d3d.cur_texs[u].w;
                sy = 1.0f / (float)s_d3d.cur_texs[u].h;
            }
            ts_ref[u * 4 + 0] = sx; ts_ref[u * 4 + 1] = sy;
            ts_ref[u * 4 + 2] = 0.0f; ts_ref[u * 4 + 3] = 0.0f;
        }
        if (memcmp(exp_ref, s_tex_cb_exp, sizeof exp_ref) ||
            memcmp(hi_ref, s_tex_cb_hi, sizeof hi_ref) ||
            memcmp(ts_ref, s_tex_cb_ts, sizeof ts_ref)) {
            fprintf(stderr, "FAIL tex_cb_cache mismatch at step %u\n", step);
            exit(1);
        }
        checks++;
    }
    printf("PASS tex_cb_cache: %llu randomized bind/draw checks, 0 mismatches\n",
           (unsigned long long)checks);
}

int main(void)
{
    test_srv_pool();
    test_tex_cb_cache();
    return 0;
}
"""


def main():
    code = backend_text(RT)
    p0 = code.index("#define SRV_POOL_HT")
    p1 = code.index("static void predraw_pass(", p0)
    prod_pool = code[p0:p1]

    t0 = code.index("static float s_tex_cb_exp[")
    t1 = min(i for i in (code.find("/* RSX_DEPTH_EXACT (1;", t0), code.find("static u32 vp_record_cb(", t0)) if i > 0)
    prod_tex_cb = code[t0:t1]

    c_src = SOURCE.replace("/* PROD_POOL */", prod_pool).replace("/* PROD_TEX_CB */", prod_tex_cb)
    with tempfile.TemporaryDirectory() as td:
        src = Path(td) / "srv_pool_test.c"
        exe = src.with_suffix(".exe")
        src.write_text(c_src, encoding="utf-8")
        cc = find_clang_cl()
        cmd = [cc, "/nologo", "/O2", "/std:c17", "/W4", "/WX",
               "-Wno-unused-function", "-Wno-unused-variable",
               str(src), f"/Fe:{exe}"]
        r = subprocess.run(cmd, cwd=td, capture_output=True, text=True)
        if r.returncode != 0:
            sys.stderr.write(r.stdout + r.stderr)
            raise SystemExit(r.returncode)
        r = subprocess.run([str(exe)], capture_output=True, text=True)
        sys.stdout.write(r.stdout)
        sys.stderr.write(r.stderr)
        if r.returncode != 0:
            raise SystemExit(r.returncode)


if __name__ == "__main__":
    main()
