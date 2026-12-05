#!/usr/bin/env python3
"""
The native W6 pass against the lifted one on the real runtime: the actual
spu_channels.c, spu_coherency.c and spu_drain.c, the lifted wwsjob and
b0173BF00, and the offline adapter (src/gt5p_native_w6_adapter.cpp).

  check   whole job from wwsjob 0x31B0 to 0x3298, lifted and native: guest memory,
          PUT-hook order, peer reservations, control state and manager hand-off.
  bench   time of the pass alone (0x5158 to its return), interleaved batches.

Offline: no game, no window. Usage:
  .venv\\Scripts\\python scripts\\test\\native_w6_runtime.py scratch\\pv\\w6_fixtures\\w6_job_05.bin [--bench 400]
"""
from __future__ import annotations

import argparse
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import native_scene_dma
import native_w6

REPO = native_w6.REPO
RT = native_w6.RUNTIME

# Host stubs the SPU runtime needs outside the game: the ones native_scene_dma.py uses.
_h = native_scene_dma.HARNESS
STUBS = _h[_h.index('/* Minimal non-SPU host stubs'):_h.index('extern uint32_t g_spu_test_irq_after;')]
STUBS = "\n".join(x for x in STUBS.splitlines() if not x.startswith('void spu_interp_run'))  # the real interpreter is linked

MAIN = r'''
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <setjmp.h>
#include <windows.h>
#include "runtime/spu/spu_context.h"
#include "runtime/spu/spu_helpers.h"
#include "runtime/spu/spu_coherency.h"
#include "include/ps3emu/geotrace.h"
#include "include/ps3emu/framerec.h"

extern void spu_indirect_branch(spu_context* ctx);
extern void spu_begin_image(int);
extern void spu_overlay_register_region(uint32_t ea, uint32_t size, int image_id);
typedef void (*spu_fn)(spu_context*);
extern spu_fn spu_lookup(uint32_t addr, int image_id);
extern int spu_run_with_halt(void (*entry)(spu_context*), spu_context* ctx);
extern void spu_mfc_release(spu_context* ctx);
extern void (*g_spu_put_hook)(uint32_t ea, uint32_t size);
extern void gt5p_wwsjob_spu_recomp_register(void);
extern void gt5p_b0173BF00_spu_recomp_register(void);
extern int gt5p_w6_pass_5158(spu_context* ctx);
extern int gt5p_w6_pass_5158_handoff(spu_context* ctx, uint32_t stop_at, uint32_t stop_visit, uint32_t stop_index, uint32_t stop_material, uint32_t stop_texture);
extern const char* gt5p_w6_last_status(void);
extern uint32_t gt5p_w6_last_reads(uint32_t* bytes);
''' + STUBS + r'''
#include "include/ps3emu/chainrec.h"
void* g_ps3_mfc_trace_dummy;

/* observers of the lifted code that only matter in the game */
void gt5p_chain_slot_claim(spu_context* c) { (void)c; }
void gt5p_chain_body_start(spu_context* c) { (void)c; }
void gt5p_chain_job_done(spu_context* c) { (void)c; }
void gt5p_chain_dep_dec(spu_context* c) { (void)c; }
void gt5p_chain_dep_exit(spu_context* c) { (void)c; }
void gt5p_chain_ready_store(spu_context* c) { (void)c; }
void gt5p_chain_w6_push(spu_context* c) { (void)c; }

static jmp_buf s_end;
static uint8_t s_end_ls[262144], s_end_gpr[2048];
void gt5p_chain_body_end(spu_context* ctx) {
    memcpy(s_end_ls, ctx->ls, 262144);
    memcpy(s_end_gpr, ctx->gpr, 2048);
    longjmp(s_end, 1);
}

int gt5p_w6_ea_readable(uint32_t ea, uint32_t n) {
    if (n == 0 || ea + n < ea) return 0;
    for (uint32_t p = ea >> 16; p <= (ea + n - 1) >> 16; ++p)
        if (!(g_vm_page_bitmap[p >> 3] & (1 << (p & 7)))) return 0;
    return 1;
}

u128 w6_test_dec(void) { u128 v; memset(&v, 0, sizeof v); v._u32[0] = 0x12345678u; return v; }

static int s_mode, s_taken, s_stopped, s_stop_at = -1, s_stop_visit = -1, s_stop_index = -1, s_stop_material = -1, s_stop_texture = -1, s_lifted_lr;
static uint32_t s_inject; /* event raised exactly at the pass's entry */
static LARGE_INTEGER s_t0, s_t1;
static uint32_t s_x_int, s_x_mask, s_x_stat, s_x_tag, s_x_resv, s_x_resv_ea, s_x_atom;
static uint8_t s_x_ls[262144], s_x_gpr[2048];
int w6_entry_hook(spu_context* ctx) {
    ctx->event_status |= s_inject;
    QueryPerformanceCounter(&s_t0);
    if (!s_mode) return 0;
    const int r = s_stop_at < 0 && s_stop_visit < 0 && s_stop_index < 0 && s_stop_material < 0 && s_stop_texture < 0 ? gt5p_w6_pass_5158(ctx) : gt5p_w6_pass_5158_handoff(ctx, (uint32_t)s_stop_at, (uint32_t)s_stop_visit, (uint32_t)s_stop_index, (uint32_t)s_stop_material, (uint32_t)s_stop_texture);
    if (r == 3 && s_lifted_lr) { ctx->ls[ctx->gpr[1]._u32[0] + 0x282] = 0x54; ctx->ls[ctx->gpr[1]._u32[0] + 0x283] = 0x50; } /* 0x5450: no entry */
    s_taken = r;
    if (r < 0) { s_stopped = 1; longjmp(s_end, 2); }
    return r;
}
static int s_bench;
void w6_exit_hook(spu_context* ctx) {
    QueryPerformanceCounter(&s_t1);
    if (s_bench) longjmp(s_end, 3);
    memcpy(s_x_ls, ctx->ls, 262144);
    memcpy(s_x_gpr, ctx->gpr, 2048);
    s_x_int = ctx->int_enable; s_x_mask = ctx->event_mask; s_x_stat = ctx->event_status; s_x_tag = ctx->mfc_tag;
    s_x_resv = ctx->resv_valid; s_x_resv_ea = ctx->resv_ea; s_x_atom = ctx->atomic_stat;
}

/* ---- fixture and guest memory ------------------------------------------- */
typedef struct {
    uint32_t magic, version, job_seq, wws_slot, hd_q, job_idx, desc_ea, desc_size;
    int32_t body_img;
    uint32_t body_src_ea, tok, init_pc, init_image_id, init_int_enable, init_event_mask, final_pc, num_ops, truncated;
    uint64_t q[4];
    uint32_t reserved[6];
} Hdr;
typedef struct { uint32_t seq, cmd, lsa, ea, size, tag, stat, bytes; } Op;
static uint8_t* s_fx;
static Hdr s_hdr;
static uint32_t* s_pages; static uint32_t s_npages; /* committed 64 KiB pages */
static uint8_t* s_img;                              /* their initial bytes */

static void need_page(uint32_t p) {
    if (g_vm_page_bitmap[p >> 3] & (1 << (p & 7))) return;
    if (!VirtualAlloc(vm_base + ((size_t)p << 16), 0x10000, MEM_COMMIT, PAGE_READWRITE)) { printf("commit failed\n"); exit(2); }
    g_vm_page_bitmap[p >> 3] |= (uint8_t)(1 << (p & 7));
    s_pages = (uint32_t*)realloc(s_pages, (s_npages + 1) * 4);
    s_pages[s_npages++] = p;
}
static uint32_t be(const uint8_t* p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

static int load(const char* path) {
    FILE* f = fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    s_fx = (uint8_t*)malloc(n);
    if (fread(s_fx, 1, n, f) != (size_t)n) return 0;
    fclose(f);
    memcpy(&s_hdr, s_fx, sizeof s_hdr);
    vm_base = (uint8_t*)VirtualAlloc(NULL, 0x100000000ull, MEM_RESERVE, PAGE_READWRITE);
    if (!vm_base || s_hdr.magic != 0x58463657u) return 0;
    const uint8_t* ls = s_fx + sizeof(Hdr);
    const uint8_t* p = ls + 262144 + 2048;
    uint8_t* have = (uint8_t*)calloc(1, 0x100000000ull >> 3); /* 512 MiB of bits, untouched pages stay unbacked */
    for (uint32_t i = 0; i < s_hdr.num_ops; ++i) {
        const Op* o = (const Op*)p;
        const uint8_t* d = p + sizeof(Op);
        const uint32_t c = o->cmd & 0xFF;
        if (o->bytes) for (uint32_t k = o->ea >> 16; k <= (o->ea + o->bytes - 1) >> 16; ++k) need_page(k);
        for (uint32_t k = 0; k < o->bytes; ++k) {
            const uint32_t a = o->ea + k;
            if (have[a >> 3] & (1 << (a & 7))) continue;
            if (c == 0x40 || c == 0xD0) vm_base[a] = d[k];
            have[a >> 3] |= (uint8_t)(1 << (a & 7)); /* a byte first written by the job is not an input */
        }
        p = d + o->bytes;
    }
    free(have);
    need_page(0x173BF00 >> 16);
    /* command memory below the captured slabs, and the tail of the IO table page */
    const uint32_t hi = be(vm_base + be(ls + 0x39BCC) + 4);
    for (uint32_t k = (hi - 0x40000) >> 16; k <= hi >> 16; ++k) need_page(k);
    s_img = (uint8_t*)malloc((size_t)s_npages << 16);
    for (uint32_t k = 0; k < s_npages; ++k) memcpy(s_img + ((size_t)k << 16), vm_base + ((size_t)s_pages[k] << 16), 0x10000);
    return 1;
}
static void restore_guest(void) {
    for (uint32_t k = 0; k < s_npages; ++k) memcpy(vm_base + ((size_t)s_pages[k] << 16), s_img + ((size_t)k << 16), 0x10000);
}

typedef struct { uint32_t ea, size; } Put;
static Put s_puts[4096]; static int s_nputs;
static void put_hook(uint32_t ea, uint32_t size) { if (s_nputs < 4096) { s_puts[s_nputs].ea = ea; s_puts[s_nputs++].size = size; } }

static __declspec(align(128)) spu_context s_c;
static int run_job(int native, uint32_t status, uint32_t mask) {
    memset(&s_c, 0, sizeof s_c);
    s_c.ls = s_c.ls_store;
    memcpy(s_c.ls_store, s_fx + sizeof(Hdr), 262144);
    memcpy(s_c.gpr, s_fx + sizeof(Hdr) + 262144, 2048);
    s_c.pc = 0x31B0u;
    s_c.image_id = 1;
    s_c.spu_id = 1;
    s_c.policy_mode = 1; /* the job manager runs as a SPURS policy module */
    s_c.int_enable = (int)s_hdr.init_int_enable;
    s_c.event_mask = mask;
    s_c.event_status = status;
    s_c.status = SPU_STATUS_RUNNING;
    s_c.resident_code[0].lsa = 0x4000u; s_c.resident_code[0].size = 144288u;
    s_c.resident_code[0].source_ea = 0x0173BF00u; s_c.resident_code[0].image_id = 36;
    s_mode = native; s_taken = 0; s_stopped = 0; s_nputs = 0;
    const int r = setjmp(s_end);
    if (r) { g_spu_trampoline_fn = NULL; return r; }
    spu_run_with_halt(spu_lookup(0x31B0u, 1), &s_c); /* the runtime's own driver */
    return 0;
}

typedef struct {
    uint8_t* mem; uint8_t end_ls[0x4000], end_gpr[2048], x_ls[262144], x_gpr[2048];
    Put puts[4096]; int nputs, peer_valid, taken;
    uint32_t peer_ev, x[7];
} Snap;
static const uint32_t kLive[][2] = {{0x27378,0x27388},{0x273A0,0x273B0},{0x38000,0x3800C},{0x39BC0,0x39C30},{0x39C80,0x3A000},{0x3AE00,0x3BE00},{0x3F8D0,0x3F9B0}};

static int one(int native, uint32_t status, uint32_t mask, uint32_t peer_ea, Snap* s) {
    static spu_context peer;
    restore_guest();
    memset(&peer, 0, sizeof peer);
    peer.event_mask = SPU_EVENT_LR; peer.spu_id = 2; peer.ls = peer.ls_store;
    if (peer_ea) { peer.resv_valid = 1; peer.resv_ea = peer_ea & ~127u; spu_coh_reserve(&peer, peer_ea); }
    const int r = run_job(native, status, mask);
    s->taken = s_taken;
    for (uint32_t k = 0; k < s_npages; ++k) memcpy(s->mem + ((size_t)k << 16), vm_base + ((size_t)s_pages[k] << 16), 0x10000);
    memcpy(s->end_ls, s_end_ls, sizeof s->end_ls); memcpy(s->end_gpr, s_end_gpr, 2048);
    memcpy(s->x_ls, s_x_ls, 262144); memcpy(s->x_gpr, s_x_gpr, 2048);
    memcpy(s->puts, s_puts, sizeof s_puts); s->nputs = s_nputs;
    s->peer_valid = peer.resv_valid; s->peer_ev = peer.event_status;
    s->x[0] = s_x_int; s->x[1] = s_x_mask; s->x[2] = s_x_stat; s->x[3] = s_x_tag; s->x[4] = s_x_resv; s->x[5] = s_x_resv ? s_x_resv_ea : 0; s->x[6] = s_x_atom;
    spu_mfc_release(&s_c); spu_mfc_release(&peer);
    return r;
}

static int diff(const Snap* a, const Snap* b, char* why) {
    for (uint32_t k = 0; k < s_npages; ++k)
        if (memcmp(a->mem + ((size_t)k << 16), b->mem + ((size_t)k << 16), 0x10000))
            for (uint32_t o = 0; o < 0x10000; ++o)
                if (a->mem[((size_t)k << 16) + o] != b->mem[((size_t)k << 16) + o]) { sprintf(why, "guest %08X", (s_pages[k] << 16) + o); return 1; }
    if (a->nputs != b->nputs || memcmp(a->puts, b->puts, a->nputs * sizeof(Put))) { sprintf(why, "PUT hook order (%d/%d)", a->nputs, b->nputs); return 1; }
    if (a->peer_valid != b->peer_valid || a->peer_ev != b->peer_ev) { sprintf(why, "peer reservation %d/%d event %X/%X", a->peer_valid, b->peer_valid, a->peer_ev, b->peer_ev); return 1; }
    for (int i = 0; i < 7; ++i) if (a->x[i] != b->x[i]) { sprintf(why, "control %d: %X/%X", i, a->x[i], b->x[i]); return 1; }
    for (int i = 0; i < 7; ++i) for (uint32_t o = kLive[i][0]; o < kLive[i][1]; ++o) if (a->x_ls[o] != b->x_ls[o]) { sprintf(why, "exit LS %05X", o); return 1; }
    for (int g = 0; g < 128; ++g) if ((g == 1 || g >= 80) && (memcmp(a->x_gpr + g * 16, b->x_gpr + g * 16, 16) || memcmp(a->end_gpr + g * 16, b->end_gpr + g * 16, 16))) { sprintf(why, "register %d", g); return 1; }
    /* manager state, without its lock-line buffer */
    for (uint32_t o = 0; o < 0x4000; ++o) if (!(o >= 0x80 && o < 0x100) && a->end_ls[o] != b->end_ls[o]) { sprintf(why, "manager LS %05X", o); return 1; }
    return 0;
}

static int check(void) {
    static Snap a, b;
    char why[200];
    int bad = 0;
    a.mem = (uint8_t*)malloc((size_t)s_npages << 16); b.mem = (uint8_t*)malloc((size_t)s_npages << 16);
    const uint8_t* ls = s_fx + sizeof(Hdr);
    const uint32_t alloc = be(ls + 0x39BCC), jump = be(ls + 0x39BDC);
    struct { const char* name; uint32_t status, mask, peer; int decline; uint32_t inject; } cs[] = {
        { "plain", 0, s_hdr.init_event_mask, 0, 0 },
        { "peer holds the allocator line", 0, s_hdr.init_event_mask, alloc, 0 },
        { "peer holds the jump line", 0, s_hdr.init_event_mask, jump, 0 },
        { "peer holds a node line", 0, s_hdr.init_event_mask, 0x4707A380u, 0 },
        { "peer holds the IO table line", 0, s_hdr.init_event_mask, 0x01AC2480u, 0 },
        { "peer holds an untouched line", 0, s_hdr.init_event_mask, alloc + 0x80u, 0 },
        { "event pending and enabled at body start", 0x2, 0x2, 0, 0 },
        { "event pending, not enabled", 0x10, 0x2, 0, 0 },
        { "enabled event raised at the pass's entry", 0, 0x2, 0, 1, 0x2 },
        { "disabled event raised at the pass's entry", 0, 0x2, 0, 0, 0x10 },
    };
    for (int i = 0; i < (int)(sizeof cs / sizeof cs[0]); ++i) {
        s_inject = cs[i].inject;
        const int ra = one(0, cs[i].status, cs[i].mask, cs[i].peer, &a);
        const int rb = one(1, cs[i].status, cs[i].mask, cs[i].peer, &b);
        const int ok = ra == 1 && rb == 1 && !diff(&a, &b, why) && b.taken == !cs[i].decline;
        if (ra != 1 || rb != 1) sprintf(why, "job end %d/%d", ra, rb);
        printf("[%s] %s: native %s (%s)%s%s; %d PUTs, peer event %X\n", ok ? "PASS" : "FAIL", cs[i].name,
               b.taken == 1 ? "taken" : "declined", b.taken == 1 ? gt5p_w6_last_status() : "event gate", ok ? "" : " - ", ok ? "" : (b.taken == cs[i].decline ? "unexpected eligibility" : why), b.nputs, b.peer_ev);
        bad += !ok;
    }
    s_inject = 0;
    free(a.mem); free(b.mem);
    return bad;
}

/* The native prefix, then the lifted suffix on the real dispatch and drain code (--handoff N: every boundary 0..N). */
static int handoff(int count) {
    static Snap a, b;
    char why[200];
    int bad = 0, same = 0;
    a.mem = (uint8_t*)malloc((size_t)s_npages << 16); b.mem = (uint8_t*)malloc((size_t)s_npages << 16);
    const uint32_t alloc = be(s_fx + sizeof(Hdr) + 0x39BCC);
    for (int peer = 0; peer < 2; ++peer)
        for (int k = 0; k <= count; ++k) {
            s_stop_at = -1;
            const int ra = one(0, 0, s_hdr.init_event_mask, peer ? alloc : 0, &a);
            s_stop_at = k;
            const int rb = one(1, 0, s_hdr.init_event_mask, peer ? alloc : 0, &b);
            const int ok = ra == 1 && rb == 1 && b.taken == 3 && !diff(&a, &b, why);
            if (!ok) { if (bad < 5) printf("    entry %d: job end %d/%d, hook %d, %s\n", k, ra, rb, b.taken, ra == 1 && rb == 1 ? why : ""); ++bad; }
            else ++same;
        }
    printf("[%s] prefix and lifted suffix on the real runtime: %d of %d identical (alone and with a peer reserving the allocator line)\n", bad ? "FAIL" : "PASS", same, same + bad);
    fflush(stdout);
    s_stop_at = -1;
    {
        int ibad = 0, isame = 0;
        for (int peer = 0; peer < 2; ++peer)
            for (int k = 0; k < count; ++k) {
                s_stop_index = -1;
                const int ra = one(0, 0, s_hdr.init_event_mask, peer ? alloc : 0, &a);
                s_stop_index = k;
                const int rb = one(1, 0, s_hdr.init_event_mask, peer ? alloc : 0, &b);
                const int ok = ra == 1 && rb == 1 && b.taken == 3 && !diff(&a, &b, why);
                if (!ok && ibad++ < 5) printf("    index %d: job end %d/%d, hook %d, %s\n", k, ra, rb, b.taken, ra == 1 && rb == 1 ? why : "");
                isame += ok;
            }
        s_stop_index = -1;
        printf("[%s] after each index read: %d of %d identical (alone and with the peer)\n", ibad || !isame ? "FAIL" : "PASS", isame, isame + ibad);
        bad += ibad + !isame;
    }
    {
        int tbad = 0, tsame = 0;
        for (int peer = 0; peer < 2; ++peer)
            for (int v = 0; v < 64; ++v) {
                s_stop_material = -1;
                const int ra = one(0, 0, s_hdr.init_event_mask, peer ? alloc : 0, &a);
                s_stop_material = v;
                const int rb = one(1, 0, s_hdr.init_event_mask, peer ? alloc : 0, &b);
                if (b.taken == 1) continue; /* this operation reads no material */
                const int ok = ra == 1 && rb == 1 && b.taken == 3 && !diff(&a, &b, why);
                if (!ok && tbad++ < 5) printf("    material %d: job end %d/%d, hook %d, %s\n", v, ra, rb, b.taken, ra == 1 && rb == 1 ? why : "");
                tsame += ok;
            }
        s_stop_material = -1;
        printf("[%s] after each material read: %d of %d identical (alone and with the peer)\n", tbad || !tsame ? "FAIL" : "PASS", tsame, tsame + tbad);
        bad += tbad + !tsame;
    }
    {
        int xbad = 0, xsame = 0;
        for (int peer = 0; peer < 2; ++peer)
            for (int v = 0; v < 64; ++v) {
                s_stop_texture = -1;
                const int ra = one(0, 0, s_hdr.init_event_mask, peer ? alloc : 0, &a);
                s_stop_texture = v;
                const int rb = one(1, 0, s_hdr.init_event_mask, peer ? alloc : 0, &b);
                if (b.taken == 1) continue; /* this operation reads no texture record */
                const int ok = ra == 1 && rb == 1 && b.taken == 3 && !diff(&a, &b, why);
                if (!ok && xbad++ < 5) printf("    texture %d: job end %d/%d, hook %d, %s\n", v, ra, rb, b.taken, ra == 1 && rb == 1 ? why : "");
                xsame += ok;
            }
        s_stop_texture = -1;
        printf("[%s] after each texture read: %d of %d identical (alone and with the peer)\n", xbad || !xsame ? "FAIL" : "PASS", xsame, xsame + xbad);
        bad += xbad + !xsame;
    }
    {
        int mbad = 0, msame = 0;
        for (int peer = 0; peer < 2; ++peer)
            for (int v = 0; v < 4096; ++v) {
                s_stop_visit = -1;
                const int ra = one(0, 0, s_hdr.init_event_mask, peer ? alloc : 0, &a);
                s_stop_visit = v;
                const int rb = one(1, 0, s_hdr.init_event_mask, peer ? alloc : 0, &b);
                if (b.taken == 1) break; /* past the last operation: the native pass ran to its end */
                const int ok = ra == 1 && rb == 1 && b.taken == 3 && !diff(&a, &b, why);
                if (!ok && mbad++ < 5) printf("    operation %d: job end %d/%d, hook %d, %s\n", v, ra, rb, b.taken, ra == 1 && rb == 1 ? why : "");
                msame += ok;
            }
        s_stop_visit = -1;
        printf("[%s] inside an entry, at each submesh operation: %d of %d identical (alone and with the peer)\n", mbad || !msame ? "FAIL" : "PASS", msame, msame + mbad);
        bad += mbad + !msame;
    }
    /* the lifted return address in the built frame: no registered entry, so the runtime cannot come back this way */
    s_lifted_lr = 1; s_stop_at = 0;
    one(0, 0, s_hdr.init_event_mask, 0, &a);
    const int r = one(1, 0, s_hdr.init_event_mask, 0, &b);
    const int same_lr = r == 1 && !diff(&a, &b, why);
    printf("[%s] with the lifted return address 0x5450 instead: job end %d, %s (lookup of 0x5450: %s, 0x549C: %s, 0x157E0: %s)\n", "INFO", r,
           same_lr ? "identical" : "not identical", spu_lookup(0x5450u, 36) ? "entry" : "none", spu_lookup(0x549Cu, 36) ? "entry" : "none", spu_lookup(0x157E0u, 36) ? "entry" : "none");
    fflush(stdout);
    return bad;
}

static int cmp_d(const void* a, const void* b) { double x = *(const double*)a, y = *(const double*)b; return x < y ? -1 : x > y; }
static void bench(int n) {
    LARGE_INTEGER f; QueryPerformanceFrequency(&f);
    double* t[2] = { (double*)malloc(n * 8), (double*)malloc(n * 8) };
    s_bench = 1;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    /* Batches of 10, alternating which side is first; everything outside the pass
     * (restoring memory, the lifted init) is outside the two timestamps. */
    for (int side = 0; side < 2; ++side) for (int w = 0; w < 5; ++w) { restore_guest(); run_job(side, 0, s_hdr.init_event_mask); spu_mfc_release(&s_c); }
    int k[2] = { 0, 0 };
    for (int batch = 0; k[0] < n || k[1] < n; ++batch)
        for (int s = 0; s < 2; ++s) {
            const int side = (batch & 1) ? 1 - s : s;
            for (int q = 0; q < 10 && k[side] < n; ++q) {
                restore_guest();
                const int r = run_job(side, 0, s_hdr.init_event_mask);
                if (r != 3 || (side && s_taken != 1)) { printf("bench run failed (%d)\n", r); exit(1); }
                t[side][k[side]++] = (double)(s_t1.QuadPart - s_t0.QuadPart) * 1e6 / (double)f.QuadPart;
                spu_mfc_release(&s_c);
            }
        }
    s_bench = 0;
    const char* nm[2] = { "lifted", "native" };
    double med[2];
    for (int s = 0; s < 2; ++s) {
        double sum = 0;
        qsort(t[s], n, 8, cmp_d);
        for (int i = 0; i < n; ++i) sum += t[s][i];
        med[s] = t[s][n / 2];
        printf("%s pass: n %d, min %.1f us, median %.1f us, p90 %.1f us, mean %.1f us\n", nm[s], n, t[s][0], med[s], t[s][n * 9 / 10], sum / n);
    }
    uint32_t bytes, reads = gt5p_w6_last_reads(&bytes);
    printf("median ratio native/lifted %.3f; native guest reads %u, %u bytes\n", med[1] / med[0], reads, bytes);
}

int main(int argc, char** argv) {
    _putenv("SPU_SN_DEFER=4"); /* as GT5 sets it */
    if (argc < 2 || !load(argv[1])) { printf("cannot load fixture\n"); return 2; }
    spu_begin_image(1);
    gt5p_wwsjob_spu_recomp_register();
    spu_begin_image(36);
    gt5p_b0173BF00_spu_recomp_register();
    spu_overlay_register_region(0x0173BF00u, 144288u, 36);
    g_spu_put_hook = put_hook;
    if (argc > 3) { const int b = handoff(atoi(argv[3])); printf("=== RUNTIME HAND-OFF %s ===\n", b ? "FAIL" : "PASS"); return b != 0; }
    const int bad = check();
    if (!bad && argc > 2) bench(atoi(argv[2]));
    printf("=== RUNTIME ADAPTER %s ===\n", bad ? "FAIL" : "PASS");
    return bad ? 1 : 0;
}
'''


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("fixture")
    ap.add_argument("--bench", type=int, default=0, metavar="N")
    ap.add_argument("--handoff", type=int, default=0, metavar="N", help="continuation study: hand over before each list entry 0..N")
    ap.add_argument("--fma", action="store_true", help="build the lifted body and the native pass with FMA")
    ap.add_argument("--profile", type=pathlib.Path, help="PGO profile for the lifted side and the runtime (as a release build has)")
    args = ap.parse_args()
    clang = r"C:\Program Files\LLVM\bin\clang-cl.exe"
    with tempfile.TemporaryDirectory(prefix="native_w6_rt_") as td:
        t = pathlib.Path(td)
        (t / "main.c").write_text(MAIN, encoding="utf-8")
        # The lifted init and the manager time themselves with the decrementer (the pass
        # does not read it). Fixed here, so that two runs of the same code agree.
        def fixed_timer(text: str) -> str:
            return '#include "spu_context.h"\nu128 w6_test_dec(void);\n' + text.replace("spu_rdch(ctx, SPU_RdDec)", "w6_test_dec()")
        (t / "body.c").write_text(fixed_timer(native_w6.patched_body().replace('if (w6_entry_hook(ctx)) { SPU_RET(ctx); }', '{ int _h = w6_entry_hook(ctx); if (_h == 3) return; if (_h) { SPU_RET(ctx); } }')), encoding="utf-8")
        shutil.copytree(native_w6.LIFTED_WWS.parent, t / "wws", ignore=lambda d, n: [x for x in n if not x.endswith(".h")])
        (t / "wws" / "wws.c").write_text(fixed_timer(native_w6.LIFTED_WWS.read_text(encoding="utf-8")), encoding="utf-8")
        inc = " ".join(f'/I"{d}"' for d in (REPO / "src", REPO / "generated" / "spu_lifted" / "b0173BF00", RT, RT / "include",
                                            RT / "runtime" / "spu", RT / "runtime" / "ppu"))
        # the release flags of CMakeLists.txt for lifted SPU sources
        arch = "-msse4.1" + (" -mfma -mavx2" if args.fma else "")
        base = f"/nologo /O2 /Ob2 /DNDEBUG /MD /W0 {arch} /D_CRT_SECURE_NO_WARNINGS {inc}"
        prof = f'-fprofile-instr-use="{args.profile}" -Wno-profile-instr-unprofiled -Wno-profile-instr-out-of-date' if args.profile else ""
        jobs = [(t / "body.c", "/std:c17 /DSPU_CODEGEN_HELPERS /DSPU_LS_NO_PROBES " + prof),
                (t / "wws" / "wws.c", "/std:c17 /DSPU_CODEGEN_HELPERS /DSPU_LS_NO_PROBES " + prof),
                (RT / "runtime" / "spu" / "spu_channels.c", prof),
                (RT / "runtime" / "spu" / "spu_coherency.c", prof),
                (RT / "runtime" / "spu" / "spu_drain.c", prof),
                (RT / "runtime" / "spu" / "spu_interp.c", prof),
                (REPO / "src" / "gt5p_native_scene.c", "/DSPU_LS_NO_PROBES " + prof),
                (REPO / "src" / "gt5p_native_w6.cpp", "/std:c++17 /EHsc -ffp-contract=off " + ("/DGT5P_NATIVE_W6_FUSED" if args.fma else "")),
                (REPO / "src" / "gt5p_native_w6_adapter.cpp", "/std:c++17 /EHsc"),
                (t / "main.c", "")]
        lines = ["@echo off", f'call "{native_w6.find_vs_vcvars()}" >nul 2>&1']
        objs = []
        for i, (src, fl) in enumerate(jobs):
            o = t / f"o{i}.obj"
            objs.append(f'"{o}"')
            lines.append(f'"{clang}" {base} {fl} /c "{src}" /Fo"{o}" || exit /b 1')
        exe = t / "w6rt.exe"
        lines.append(f'"{clang}" /nologo /MD {" ".join(objs)} /Fe"{exe}" || exit /b 1')
        (t / "b.cmd").write_text("\r\n".join(lines), encoding="utf-8")
        r = subprocess.run(["cmd", "/c", str(t / "b.cmd")], capture_output=True, text=True)
        if r.returncode:
            print("BUILD FAILED\n", r.stdout[-4000:], r.stderr[-4000:])
            return 2
        cmd = [str(exe), args.fixture] + ([str(args.bench)] if args.bench else []) + (["0", str(args.handoff)] if args.handoff else [])
        out = subprocess.run(cmd, timeout=900, capture_output=True, text=True)
        print(out.stdout, end="")
        if out.stderr.strip():
            print("stderr:", "\n".join(out.stderr.strip().splitlines()[:40]))
        return out.returncode


if __name__ == "__main__":
    raise SystemExit(main())
