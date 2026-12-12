/* Offline exactness test for tex_unit_memo.h.
 *
 * A model of the replay pre-pass's per-unit texture resolution, written to
 * follow the production decision order (rsx_d3d12_backend.c, the unit loop
 * after RSX_SRV_SHARE): constant remap -> display copy; a texture over a
 * depth surface (depth copy, depth list first) or the display; a sub-viewport
 * capture; a cube target; a plain target view or its self-copy; an uploaded
 * texture slot (used this frame: returned at once; else checked, re-uploaded
 * into a slot not used this frame); otherwise a null view. Each draw starts
 * with its flags zeroed and resolves its sampled units in order.
 *
 * Two pipelines run on the same draw stream and the same world events
 * (targets created and retired, sub-viewport captures, depth surfaces added,
 * guest texture bytes changing between frames, frames ending):
 *   A resolves every unit;
 *   B consults the memo first and replays a kept result.
 * Every draw's slots (view), flags, tex_rt, constants and the global
 * depth-request state must be identical, and the world (slot table, uploads,
 * copies made) must evolve identically.
 *
 * Mutants (argv[1]): 0 the memo as built; 1 ignores the depth-surface list
 * generation; 2 ignores the frame; 3 keeps self-copy results; 4 ignores the
 * target table generation; 5 keeps display-copy results. Each mutant must
 * produce mismatches (the model has teeth); the real memo must produce none.
 * Mutants 3 and 5 are informational: they show whether an exclusion is needed
 * in the model or only conservative.
 * Exit 0 when the expectation holds. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "tex_unit_memo.h"

static int g_mutant;

/* ---- the world ---------------------------------------------------------- */
#define NT 8      /* targets */
#define NS 14     /* texture slots: fewer than the offsets, so slots are reused */
#define NZ 4
typedef struct { uint32_t off; int alive; int gen; void* res; void* self; uint32_t w; } Tgt;
typedef struct { uint32_t key; int used; uint32_t bytes_seen; void* res; int uploads; } Slot;
typedef struct {
    Tgt t[NT]; uint32_t rtm_gen;
    Slot s[NS];
    uint32_t zs[NZ]; int nzs; uint32_t zs_gen;
    void* subvp[4]; uint32_t subvp_key[4]; int subvp_n;
    void* scr; void* dep;
    uint32_t guest[64];       /* guest bytes per texture offset index */
    uint64_t frame;
    uint32_t dz_want, dz_src;
    int nres;                 /* resource identities handed out */
    int self_made, dep_made, scr_made;
} World;

static void* new_res(World* w) { return (void*)(uintptr_t)(0x1000 + 16 * (++w->nres)); }

typedef struct { uint32_t off; uint8_t set, cube, fmt, remap_const; uint16_t w, h; uint32_t pad; } Rec;

typedef struct {
    Rec tex[TUM_UNITS];
    uint32_t mask, rt_off, rt_mrt[3], sten26, has_cb, cube_bits;
    /* outputs */
    TumView slot[TUM_UNITS];
    TumFlags f;
    int32_t tex_rt[TUM_UNITS];
    float ts[4][4];
    uint8_t ts_written;
} Draw;

static int tgt_find(World* w, uint32_t off)
{
    for (int i = 0; i < NT; i++) if (w->t[i].alive && w->t[i].off == off) return i;
    return -1;
}

/* the srv writer: what the slot ends up holding */
static void put(TumView* v, void* res, uint32_t fmt, uint32_t map, uint8_t cube)
{
    v->valid = 1; v->res = res; v->fmt = fmt; v->map = map; v->cube = cube;
}

static void resolve_unit(World* w, Draw* d, int u)
{
    const Rec* r = &d->tex[u];
    TumView* v = &d->slot[u];
    d->tex_rt[u] = -1;
    if (!r->set) { put(v, NULL, 1, 0, 0); return; }
    if (r->remap_const) {   /* constant channels: any valid view, the display copy */
        if (!w->scr) { w->scr = new_res(w); w->scr_made++; }
        put(v, w->scr, 2, 0x55, 0); return;
    }
    /* over something rendered: depth surface first, then display (off 0) */
    for (int k = 0; k < w->nzs; k++)
        if (w->zs[k] == r->off) {
            if (!w->dep) { w->dep = new_res(w); w->dep_made++; }
            w->dz_src = r->off ^ 0x40; d->f.tex_dz |= (uint8_t)(1u << (u & 7)); d->f.dz_sel = (uint16_t)(u * 3);
            w->dz_want = r->off;
            put(v, w->dep, 3, 0, 0); return;
        }
    if (r->off == 0 && u < 4) {
        if (!w->scr) { w->scr = new_res(w); w->scr_made++; }
        d->f.tex_disp |= (uint8_t)(1u << u);
        put(v, w->scr, 2, 0, 0); return;
    }
    int rt = tgt_find(w, r->off);
    /* sub-viewport capture of the same size (only when no target) */
    if (rt < 0)
        for (int i = 0; i < w->subvp_n; i++)
            if (w->subvp_key[i] == r->w) { put(v, w->subvp[i], 2, 0, 0); return; }
    if (rt >= 0 && r->cube) {   /* cube target: written outside the SRV cache */
        d->f.tex_rtcube = (uint8_t)(rt + 1);
        v->valid = 0; v->res = w->t[rt].res; return;
    }
    if (rt >= 0) {
        void* src = w->t[rt].res;
        d->tex_rt[u] = rt;
        if (u < 4 && d->has_cb) {
            float sx = (float)r->w / (float)w->t[rt].w;
            d->ts[u][0] = sx; d->ts[u][1] = sx; d->ts[u][2] = 0; d->ts[u][3] = 0;
            d->f.tsm |= (uint8_t)(1u << u);
            if (sx != 1.0f) d->f.tex_sc |= (uint8_t)(1u << u);
        }
        int self = d->rt_off == r->off, st = 0;
        for (int m = 0; m < 3 && !self; m++) if (d->rt_mrt[m] == r->off) { self = 1; st = m + 1; }
        if (self && !d->sten26) {
            if (!w->t[rt].self) { w->t[rt].self = new_res(w); w->self_made++; }
            src = w->t[rt].self; d->f.tex_self |= (uint16_t)(1u << u); d->tex_rt[u] = -1;
            d->f.self_tgt |= (uint32_t)st << (2 * u);
        }
        put(v, src, 4, 0, 0); return;
    }
    if (r->fmt) {   /* upload */
        int i, free_i = -1;
        for (i = 0; i < NS; i++) if (w->s[i].res && w->s[i].key == r->off) break;
        if (i < NS) {
            if (!w->s[i].used) {
                uint32_t now = w->guest[(r->off >> 8) & 63];
                if (w->s[i].bytes_seen != now) { w->s[i].res = new_res(w); w->s[i].uploads++; w->s[i].bytes_seen = now; }
                w->s[i].used = 1;
            }
        } else {
            for (int k = 0; k < NS; k++) if (!w->s[k].used) { free_i = k; break; }
            if (free_i < 0) { put(v, NULL, 1, 0, 0); return; }
            i = free_i;
            w->s[i].key = r->off; w->s[i].res = new_res(w); w->s[i].uploads++;
            w->s[i].bytes_seen = w->guest[(r->off >> 8) & 63]; w->s[i].used = 1;
        }
        put(v, w->s[i].res, 5u + r->fmt, 0x10u + r->fmt, r->cube); return;
    }
    put(v, NULL, 1, 0, 0);
}

/* ---- pipeline B: the memo around the same resolver ---------------------- */
static void ctx_of(const World* w, const Draw* d, TumCtx* c)
{
    memset(c, 0, sizeof *c);
    c->frame = g_mutant == 2 ? 0 : w->frame;
    c->rtm_gen = g_mutant == 4 ? 0 : w->rtm_gen;
    c->subvp_n = w->subvp_n; c->scr = w->scr; c->dep = w->dep;
    c->zs_gen = g_mutant == 1 ? 0 : w->zs_gen;
    c->rt_off = d->rt_off; memcpy(c->rt_mrt, d->rt_mrt, sizeof c->rt_mrt);
    c->sten26 = d->sten26; c->has_cb = d->has_cb;
}

static void resolve_draw(World* w, Draw* d, TumMemo* m)
{
    memset(&d->f, 0, sizeof d->f);
    d->f.dz_want = w->dz_want; d->f.dz_src = w->dz_src;
    for (int u = 0; u < TUM_UNITS; u++) { d->tex_rt[u] = -1; }
    for (int u = 0; u < TUM_UNITS; u++) {
        if (!(d->mask & (1u << u))) continue;
        if (!m) { resolve_unit(w, d, u); continue; }
        TumCtx c; ctx_of(w, d, &c);
        const uint32_t cb = (d->cube_bits >> u) & 1u;
        const TumEntry* e = tum_lookup(m, u, &c, cb, &d->tex[u], sizeof d->tex[u]);
        if (e) {
            put(&d->slot[u], e->view.res, e->view.fmt, e->view.map, e->view.cube);
            d->f.tex_sc |= e->sc; d->f.tex_mip |= e->mip; d->tex_rt[u] = e->tex_rt;
            if (e->has_ts) { memcpy(d->ts[u], e->ts, sizeof e->ts); d->f.tsm |= (uint8_t)(1u << u); }
            continue;
        }
        /* resolve with sentinels in the single-assignment fields */
        TumFlags pre = d->f;
        const uint16_t dzs = d->f.dz_sel; const uint8_t rtc = d->f.tex_rtcube;
        const uint32_t dzw = w->dz_want, dzr = w->dz_src;
        d->f.dz_sel = TUM_SENT_U16; d->f.tex_rtcube = TUM_SENT_U8;
        w->dz_want = TUM_SENT_U32; w->dz_src = TUM_SENT_U32;
        pre.dz_sel = TUM_SENT_U16; pre.tex_rtcube = TUM_SENT_U8; pre.dz_want = pre.dz_src = TUM_SENT_U32;
        resolve_unit(w, d, u);
        TumFlags post = d->f; post.dz_want = w->dz_want; post.dz_src = w->dz_src;
        if (d->f.dz_sel == TUM_SENT_U16) d->f.dz_sel = dzs;
        if (d->f.tex_rtcube == TUM_SENT_U8) d->f.tex_rtcube = rtc;
        if (w->dz_want == TUM_SENT_U32) w->dz_want = dzw;
        if (w->dz_src == TUM_SENT_U32) w->dz_src = dzr;
        if (g_mutant == 3) { post.tex_self = pre.tex_self; post.self_tgt = pre.self_tgt; }
        void* excl[6]; int ne = 0;
        if (g_mutant != 5) { excl[ne++] = w->scr; excl[ne++] = w->dep; }
        for (int i = 0; i < w->subvp_n; i++) excl[ne++] = w->subvp[i];
        tum_keep(m, u, &c, cb, &d->tex[u], sizeof d->tex[u], &pre, &post, d->tex_rt[u], d->ts[u],
                 &d->slot[u], excl, ne);
    }
    d->f.dz_want = w->dz_want; d->f.dz_src = w->dz_src;
}

/* ---- driver ------------------------------------------------------------- */
static uint64_t rng = 88172645463325252ull;
static uint32_t rnd(uint32_t n) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return (uint32_t)(rng % n); }

static const uint32_t OFFS[] = { 0, 0x100, 0x200, 0x300, 0x400, 0x500, 0x600, 0x700, 0x800, 0x900,
                                 0xA00, 0xB00, 0xC00, 0xD00, 0xE00, 0xF00, 0x1000, 0x1100 };
#define NOFF (sizeof OFFS / sizeof OFFS[0])

/* The same event in both worlds; resources come from each world's counter,
 * which stay equal only while both worlds did the same work. In production
 * targets and the depth-surface list are built before the unit loop (the
 * pre-pass's first loop), so most events happen at a frame's start (scale 10);
 * a few happen between draws (scale 1000) to cover the context checks. */
static void world_event(World* a, World* b, uint32_t scale)
{
    const uint32_t k = rnd(scale);
    for (int pass = 0; pass < 2; pass++) {
        World* w = pass ? b : a;
        uint64_t save = rng;
        if (k < 3) {          /* target created */
            int i = (int)rnd(NT);
            w->t[i].alive = 1; w->t[i].off = OFFS[2 + rnd(10)]; w->t[i].res = new_res(w); w->t[i].self = NULL;
            w->t[i].w = 64u << rnd(3); w->rtm_gen++;
        } else if (k < 5) {   /* target retired */
            int i = (int)rnd(NT);
            if (w->t[i].alive) { w->t[i].alive = 0; w->rtm_gen++; }
        } else if (k < 7) {   /* depth surface drawn */
            if (w->nzs < NZ) { w->zs[w->nzs++] = OFFS[2 + rnd(10)]; w->zs_gen++; }
        } else if (k < 8) {   /* sub-viewport capture */
            if (w->subvp_n < 4) { w->subvp[w->subvp_n] = new_res(w); w->subvp_key[w->subvp_n] = 64u << rnd(3); w->subvp_n++; }
        }
        if (!pass) rng = save; /* replay the same random choices for b */
    }
}

static void end_frame(World* w)
{
    w->frame++;
    for (int i = 0; i < NS; i++) w->s[i].used = 0;
    for (int i = 0; i < 2; i++) w->guest[rnd(NOFF)]++;   /* guest bytes of two textures changed */
    if (rnd(8) == 0) { w->nzs = 0; w->zs_gen++; }
    if (rnd(6) == 0) w->subvp_n = 0;
    /* the display and depth copies persist across frames, remade at times */
    if (rnd(10) == 0 && w->scr) w->scr = new_res(w);
    if (rnd(10) == 0 && w->dep) w->dep = new_res(w);
}

static int same_draw(const Draw* x, const Draw* y)
{
    for (int u = 0; u < TUM_UNITS; u++) {
        if (!(x->mask & (1u << u))) continue;
        const TumView* p = &x->slot[u]; const TumView* q = &y->slot[u];
        if (p->valid != q->valid || p->res != q->res || (p->valid && (p->fmt != q->fmt || p->map != q->map || p->cube != q->cube)))
            return 0;
        if (x->tex_rt[u] != y->tex_rt[u]) return 0;
        if (u < 4 && (x->f.tsm & (1u << u)) && memcmp(x->ts[u], y->ts[u], sizeof x->ts[u])) return 0;
    }
    return !memcmp(&x->f, &y->f, sizeof x->f);
}

int main(int argc, char** argv)
{
    g_mutant = argc > 1 ? atoi(argv[1]) : 0;
    const int frames = argc > 2 ? atoi(argv[2]) : 400;
    static World wa, wb;
    static TumMemo memo;
    memset(&wa, 0, sizeof wa);
    for (int i = 0; i < 3; i++) { wa.t[i].alive = 1; wa.t[i].off = OFFS[2 + i]; wa.t[i].res = new_res(&wa); wa.t[i].w = 64; }
    wb = wa;
    uint64_t draws = 0, units = 0, bad = 0;
    Rec mats[24];
    for (int i = 0; i < 24; i++) {
        memset(&mats[i], 0, sizeof mats[i]);
        mats[i].off = OFFS[rnd(NOFF)]; mats[i].set = rnd(10) != 0; mats[i].fmt = (uint8_t)rnd(4);
        mats[i].w = mats[i].h = (uint16_t)(64u << rnd(3)); mats[i].cube = rnd(6) == 0;
        mats[i].remap_const = rnd(20) == 0;
    }
    /* the scene repeats from frame to frame: the stream state carries over */
    Draw base; memset(&base, 0, sizeof base);
    for (int u = 0; u < TUM_UNITS; u++) base.tex[u] = mats[rnd(24)];
    base.mask = 0xFFFFu; base.rt_off = OFFS[2 + rnd(4)]; base.has_cb = 1;
    for (int f = 0; f < frames; f++) {
        for (int e = 0; e < 3; e++) world_event(&wa, &wb, 10);
        const int nd = 200 + (int)rnd(200);
        for (int i = 0; i < nd; i++) {
            /* draws mostly change one or two units, sometimes the target or mask */
            const uint32_t c = rnd(100);
            if (c < 60) base.tex[rnd(4)] = mats[rnd(24)];
            else if (c < 75) base.tex[rnd(TUM_UNITS)] = mats[rnd(24)];
            else if (c < 80) base.rt_off = OFFS[2 + rnd(6)];
            else if (c < 83) base.rt_mrt[0] = rnd(2) ? 0 : OFFS[2 + rnd(6)];
            else if (c < 86) base.mask = 0xFFFFu >> rnd(12);
            else if (c < 88) base.sten26 = rnd(2);
            else if (c < 90) base.has_cb = rnd(4) != 0;
            base.cube_bits = 0;
            for (int u = 0; u < TUM_UNITS; u++) if (base.tex[u].cube && rnd(8)) base.cube_bits |= 1u << u;
            world_event(&wa, &wb, 1000);
            Draw da = base, db = base;
            resolve_draw(&wa, &da, NULL);
            resolve_draw(&wb, &db, &memo);
            draws++;
            for (int u = 0; u < TUM_UNITS; u++) units += (base.mask >> u) & 1u;
            if (!same_draw(&da, &db)) {
                if (bad < 3 && g_mutant == 0)
                    fprintf(stderr, "mismatch frame %d draw %d\n", f, i);
                bad++;
            }
        }
        { const uint64_t save = rng; end_frame(&wa); rng = save; end_frame(&wb); }
    }
    /* world evolution must match too */
    int world_bad = wa.nres != wb.nres || wa.self_made != wb.self_made;
    for (int i = 0; i < NS; i++) world_bad |= wa.s[i].uploads != wb.s[i].uploads;
    printf("mutant %d: %llu draws, %llu units, memo hits %llu (%.1f%% of units), kept %llu, refused %llu, "
           "draw mismatches %llu, world %s\n", g_mutant, (unsigned long long)draws, (unsigned long long)units,
           (unsigned long long)memo.hits, 100.0 * (double)memo.hits / (double)(units ? units : 1),
           (unsigned long long)memo.kept, (unsigned long long)memo.refused, (unsigned long long)bad,
           world_bad ? "DIFFERS" : "same");
    const int failed = bad || world_bad;
    if (g_mutant == 0) return failed ? 1 : 0;
    if (g_mutant == 3 || g_mutant == 5) return 0;   /* informational: conservative exclusions */
    return failed ? 0 : 1;   /* a mutant must be caught */
}
