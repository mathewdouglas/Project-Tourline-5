#!/usr/bin/env python3
"""Offline bit-exact stress test for libs/video/rsx_async_prep.h.

Runs 20,000 randomized draws, clears, constant-bank updates, VP ucode updates,
inline NV308A memwrites, ring wrap-arounds, and drain barriers through both
synchronous execution and the async-prep worker thread, verifying identical
call order, reconstructed rsx_state bytes, and guest memory bytes at every step.
"""
import os
import subprocess
import sys
import tempfile
from pathlib import Path

RT = Path(os.environ.get("PS3RECOMP_DIR", "D:/pt5-release/rt-perf"))

TEST_C = r"""
#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "rsx_async_prep.h"

void rsx_state_init(rsx_state* s) { memset(s, 0, sizeof(*s)); }
/* The walker reports which attribute groups changed; all of them is always right. */
u32 rsx_take_written(const rsx_state* s) { (void)s; return 0xFFFFFFFFu; }

static uint64_t fnv64(uint64_t h, const void* p, size_t n) {
    const uint8_t* b = (const uint8_t*)p;
    for (size_t i = 0; i < n; i++) { h ^= b[i]; h *= 1099511628211ULL; }
    return h;
}

typedef struct Harness {
    const rsx_state* cur;
    uint8_t mem[4096];
    uint64_t hash;
    uint32_t count;
} Harness;

static void h_set_state(void* ud, const rsx_state* s) { ((Harness*)ud)->cur = s; }

static void h_hash_state(Harness* h, uint32_t tag, uint32_t a, uint32_t b, uint32_t c) {
    const rsx_state* s = h->cur;
    uint32_t meta[4] = { tag, a, b, c };
    h->hash = fnv64(h->hash, meta, sizeof(meta));
    h->hash = fnv64(h->hash, (const u8*)s + RSX_PREP_SLICE_A_OFF, RSX_PREP_SLICE_A_SZ);
    h->hash = fnv64(h->hash, (const u8*)s + RSX_PREP_SLICE_B_OFF, RSX_PREP_SLICE_B_SZ);
    h->hash = fnv64(h->hash, s->vertex_constants, sizeof(s->vertex_constants));
    h->hash = fnv64(h->hash, s->vp_ucode, s->vp_ucode_bytes);
    h->hash = fnv64(h->hash, &s->vc_gen, sizeof(s->vc_gen));
    h->hash = fnv64(h->hash, &s->vp_ucode_gen, sizeof(s->vp_ucode_gen));
    h->hash = fnv64(h->hash, h->mem, sizeof(h->mem));
    h->count++;
}

static void h_draw_indexed(void* ud, u32 p, u32 f, u32 c) { h_hash_state((Harness*)ud, 1, p, f, c); }
static void h_draw_arrays(void* ud, u32 p, u32 f, u32 c)  { h_hash_state((Harness*)ud, 2, p, f, c); }
static void h_draw_imm(void* ud, u32 p, const float (*pos)[4], u32 c) {
    Harness* h = (Harness*)ud;
    h_hash_state(h, 3, p, c, 0);
    h->hash = fnv64(h->hash, pos, c * 16u);
    h->hash = fnv64(h->hash, h->cur->imm_attr, c * RSX_MAX_VERTEX_ATTRIBS * 16u);
}
static void h_clear(void* ud, u32 fl, u32 col, float d, u8 st) {
    u32 db; memcpy(&db, &d, 4);
    h_hash_state((Harness*)ud, 4, fl, col, db ^ st);
}
static void h_bind_tex(void* ud, u32 unit, const rsx_texture_state* t) {
    Harness* h = (Harness*)ud;
    h->hash = fnv64(h->hash, &unit, 4);
    h->hash = fnv64(h->hash, t, sizeof(*t));
    h->count++;
}
static void h_memwrite(void* ud, u32 ea, const u8* data, u32 n) {
    Harness* h = (Harness*)ud;
    if (ea + n <= sizeof(h->mem)) memcpy(h->mem + ea, data, n);
}
static void h_label_write(void* ud, u32 addr, u32 val, u32 kind) {
    Harness* h = (Harness*)ud;
    u32 rec[3] = { addr, val, kind };
    h->hash = fnv64(h->hash, rec, sizeof(rec));
    h->count++;
}

static uint64_t rng = 0x517CC1B727220A95ULL;
static uint32_t rnd32(void) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return (uint32_t)rng; }

int main(void) {
    static Harness sync_h, async_h;
    static rsx_state st;
    static RsxPrepQueue q;
    memset(&sync_h, 0, sizeof(sync_h));
    memset(&async_h, 0, sizeof(async_h));
    sync_h.hash = async_h.hash = 14695981039346656037ULL;
    rsx_state_init(&st);
    sync_h.cur = &st;

    RsxPrepCallbacks cb = {
        &async_h, h_set_state, h_draw_indexed, h_draw_arrays,
        h_draw_imm, h_clear, h_bind_tex, h_memwrite, h_label_write
    };
    if (!rsx_prep_start(&q, &cb)) { printf("FAIL start\n"); return 1; }

    for (int i = 0; i < 20000; i++) {
        /* Mutate random fixed fields */
        st.surface_color_offset[0] = rnd32();
        st.shader_program = rnd32();
        st.index_array_offset = rnd32();
        st.textures[rnd32() & 15].offset = rnd32();
        st.vertex_attribs[rnd32() & 15].offset = rnd32();

        /* Mutate random vertex_constants range ~40% of steps */
        if ((rnd32() & 7) < 3) {
            u32 lo = rnd32() % (RSX_MAX_VERTEX_CONSTANTS - 16);
            u32 cnt = 1 + (rnd32() & 15);
            for (u32 k = 0; k < cnt; k++)
                for (int j = 0; j < 4; j++) { u32 bits = rnd32(); memcpy(&st.vertex_constants[lo + k][j], &bits, 4); }
            if (!st.vertex_constants_dirty) { st.vertex_constants_lo = lo; st.vertex_constants_hi = lo + cnt - 1; st.vertex_constants_dirty = 1; }
            else { if (lo < st.vertex_constants_lo) st.vertex_constants_lo = lo; if (lo + cnt - 1 > st.vertex_constants_hi) st.vertex_constants_hi = lo + cnt - 1; }
            st.vc_gen++;
        }
        /* Mutate VP ucode ~10% of steps */
        if ((rnd32() & 15) == 0) {
            u32 nb = (1 + (rnd32() & 31)) * 16u;
            for (u32 k = 0; k < nb; k++) st.vp_ucode[k] = (u8)rnd32();
            st.vp_ucode_bytes = nb;
            st.vp_ucode_gen++;
        }

        uint32_t kind = rnd32() % 10;
        if (kind < 5) {
            u32 p = 5, f = rnd32() & 0xFFFF, c = 3 + (rnd32() % 300);
            h_draw_indexed(&sync_h, p, f, c);
            rsx_prep_push_draw_indexed(&q, &st, p, f, c);
        } else if (kind == 5) {
            u32 p = 5, f = rnd32() & 0xFF, c = 6;
            h_draw_arrays(&sync_h, p, f, c);
            rsx_prep_push_draw_arrays(&q, &st, p, f, c);
        } else if (kind == 6) {
            u32 n = 1 + (rnd32() & 7);
            st.imm_count = n;
            for (u32 k = 0; k < n; k++) {
                for (int j = 0; j < 4; j++) st.imm_pos[k][j] = (float)(k * 4 + j);
                for (int a = 0; a < 16; a++) for (int j = 0; j < 4; j++) st.imm_attr[k][a][j] = (float)(a + j);
            }
            h_draw_imm(&sync_h, 8, st.imm_pos, n);
            rsx_prep_push_draw_immediate(&q, &st, 8, st.imm_pos, n);
        } else if (kind == 7) {
            u32 fl = 0xF3, col = rnd32(); float d = 1.0f; u8 sv = (u8)rnd32();
            h_clear(&sync_h, fl, col, d, sv);
            rsx_prep_push_clear(&q, &st, fl, col, d, sv);
        } else if (kind == 8) {
            u32 u = rnd32() & 15;
            h_bind_tex(&sync_h, u, &st.textures[u]);
            rsx_prep_push_bind_tex(&q, u, &st.textures[u]);
        } else {
            u8 buf[16]; for (int k = 0; k < 16; k++) buf[k] = (u8)rnd32();
            u32 ea = (rnd32() % 255) * 16u;
            h_memwrite(&sync_h, ea, buf, 16);
            rsx_prep_push_memwrite(&q, ea, buf, 16);
        }
        if ((i % 257) == 0) {
            rsx_prep_drain(&q);
            if (sync_h.hash != async_h.hash || sync_h.count != async_h.count ||
                memcmp(sync_h.mem, async_h.mem, sizeof(sync_h.mem)) != 0) {
                printf("FAIL at i=%d sync=(%u, %llx) async=(%u, %llx)\n",
                       i, sync_h.count, (unsigned long long)sync_h.hash,
                       async_h.count, (unsigned long long)async_h.hash);
                rsx_prep_stop(&q);
                return 1;
            }
        }
    }
    rsx_prep_stop(&q);
    int ok = (sync_h.hash == async_h.hash) && (sync_h.count == async_h.count) &&
             (memcmp(sync_h.mem, async_h.mem, sizeof(sync_h.mem)) == 0);
    printf("PASS=%d cmds=%llu drains=%llu count=%u hash=%016llx\n",
           ok, (unsigned long long)q.cmds_pushed, (unsigned long long)q.drains,
           async_h.count, (unsigned long long)async_h.hash);
    return ok ? 0 : 1;
}
"""

def main():
    cc = r"C:\Program Files\LLVM\bin\clang-cl.exe"
    with tempfile.TemporaryDirectory() as td:
        cpath = Path(td) / "test_async_prep.c"
        epath = Path(td) / "test_async_prep.exe"
        cpath.write_text(TEST_C)
        cmd = [cc, "/O2", f"/I{RT / 'libs/video'}", f"/I{RT / 'include'}", str(cpath), f"/Fe:{epath}"]
        r = subprocess.run(cmd, capture_output=True, text=True)
        if r.returncode != 0:
            print(r.stdout + r.stderr)
            sys.exit(r.returncode)
        r2 = subprocess.run([str(epath)], capture_output=True, text=True)
        print(r2.stdout + r2.stderr, end="")
        sys.exit(r2.returncode)

if __name__ == "__main__":
    main()
