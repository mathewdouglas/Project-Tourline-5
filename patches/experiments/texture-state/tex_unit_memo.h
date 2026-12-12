/* RSX_TEX_UNIT_MEMO: per-unit reuse of the replay pre-pass's texture
 * resolution (experimental, not in the production patch; default off).
 *
 * RSX_SRV_SHARE reuses a whole texture table when every sampled unit of a draw
 * equals the previous resolving draw's. In races most consecutive draws differ
 * in one or two units (a new material texture on unit 0, the same lighting,
 * shadow and environment maps on the rest), so a share miss resolves all of
 * them again. This memo remembers, per unit, the last resolution's input
 * record and its result, and replays the result when the unit's record and the
 * draw context match, writing the same view into the draw's own table slot.
 *
 * Only results whose meaning cannot change while the context holds are kept:
 *   - an uploaded texture (a slot used this frame is never evicted or
 *     re-uploaded within the frame: vp_upload_tex_slot returns it at once);
 *   - a null view;
 *   - a plain render-target view (no self-copy): the target table generation
 *     is part of the context.
 * Depth-copy, display-copy, constant-remap, sub-viewport, depth-format (zb)
 * shadow, cube-target and self-copy results are never kept; those units
 * resolve as before.
 *
 * Context (all must equal the entry's): pre-pass frame identity, target
 * table generation, sub-viewport capture count, display and depth copy
 * pointers, the depth-surface list generation, the colour targets (rt_off,
 * three MRT offsets), stencil bit 26, whether the draw has a constant slot,
 * and the unit's cube bit. Inputs: the unit's whole texture record (bytes).
 *
 * Outputs a hit reproduces: the view (resource, format, mapping, cube) written
 * through the normal writer (which skips a write the slot already holds), the
 * unit's bits of tex_sc / tex_mip, tex_rt[u], and for units 0-3 with a
 * constant slot the four texture-scale constants (and the SRV_SHARE capture
 * of them). Writes the resolution made to other per-draw or global state are
 * detected with sentinels; a resolution that made any is not kept.
 *
 * Header-only, C99, no D3D types: resources are opaque pointers so the same
 * code runs in the offline test (tex_unit_memo_test.c). */
#ifndef TEX_UNIT_MEMO_H
#define TEX_UNIT_MEMO_H

#include <stdint.h>
#include <string.h>

#ifndef TUM_UNITS
#define TUM_UNITS 16
#endif
#ifndef TUM_REC_MAX
#define TUM_REC_MAX 64      /* bytes of one unit's texture record */
#endif

typedef struct {
    uint64_t frame;          /* pre-pass frame identity (frame count, parity) */
    uint32_t rtm_gen;        /* target table generation */
    int32_t  subvp_n;        /* sub-viewport captures */
    const void* scr;         /* display copy */
    const void* dep;         /* depth copy */
    uint32_t zs_gen;         /* depth-surface list generation */
    uint32_t rt_off, rt_mrt[3], sten26, has_cb;
} TumCtx;

/* Per-draw fields the unit loop writes, sampled before and after one unit's
 * resolution. The caller fills `pre` with sentinels in the single-assignment
 * fields (dz_sel, tex_rtcube, dz_want, dz_src) and restores them if untouched. */
typedef struct {
    uint8_t  tex_sc, tex_dz, tex_disp, tex_mip, tex_rtcube;
    uint16_t tex_self, dz_sel, tex_shd;
    uint32_t self_tgt;
    uint8_t  tsm;
    uint32_t dz_want, dz_src;
} TumFlags;

#define TUM_SENT_U8  0xFFu
#define TUM_SENT_U16 0xFFFFu
#define TUM_SENT_U32 0xFFFFFFFFu

/* The view the resolution left in the draw's slot (the SRV cache's entry). */
typedef struct {
    int valid;
    void* res;
    uint32_t fmt, map;
    uint8_t cube;
} TumView;

typedef struct {
    int valid;
    TumCtx ctx;
    uint32_t cube_bit;
    uint32_t rec_n;
    uint8_t rec[TUM_REC_MAX];
    /* result */
    TumView view;
    uint8_t sc, mip;          /* this unit's bit set */
    int32_t tex_rt;
    uint8_t has_ts;
    float ts[4];
} TumEntry;

typedef struct {
    TumEntry e[TUM_UNITS];
    uint64_t hits, misses, kept, refused;
} TumMemo;

static inline int tum_ctx_eq(const TumCtx* a, const TumCtx* b)
{
    return a->frame == b->frame && a->rtm_gen == b->rtm_gen && a->subvp_n == b->subvp_n &&
           a->scr == b->scr && a->dep == b->dep && a->zs_gen == b->zs_gen &&
           a->rt_off == b->rt_off && a->rt_mrt[0] == b->rt_mrt[0] && a->rt_mrt[1] == b->rt_mrt[1] &&
           a->rt_mrt[2] == b->rt_mrt[2] && a->sten26 == b->sten26 && a->has_cb == b->has_cb;
}

/* The entry to replay for unit u, or NULL. */
static inline const TumEntry* tum_lookup(TumMemo* m, int u, const TumCtx* ctx, uint32_t cube_bit,
                                         const void* rec, uint32_t rec_n)
{
    const TumEntry* e = &m->e[u];
    if (e->valid && e->rec_n == rec_n && e->cube_bit == cube_bit && tum_ctx_eq(&e->ctx, ctx) &&
        !memcmp(e->rec, rec, rec_n)) { m->hits++; return e; }
    m->misses++;
    return NULL;
}

/* After unit u resolved itself: keep its result if it is one of the kinds
 * listed above. `pre`/`post` are the per-draw fields around the resolution
 * (pre with sentinels), `excl` the resources that must never be kept (display
 * copy, depth copy, sub-viewport captures), `ts` the constants written when
 * post.tsm gained bit u. Returns 1 if kept. */
static inline int tum_keep(TumMemo* m, int u, const TumCtx* ctx, uint32_t cube_bit,
                           const void* rec, uint32_t rec_n,
                           const TumFlags* pre, const TumFlags* post, int32_t tex_rt,
                           const float* ts, const TumView* view,
                           void* const* excl, int nexcl)
{
    TumEntry* e = &m->e[u];
    e->valid = 0;
    const uint32_t b = 1u << u;
    int ok = rec_n <= TUM_REC_MAX && view->valid;
    /* single-assignment fields untouched */
    ok = ok && post->dz_sel == pre->dz_sel && post->tex_rtcube == pre->tex_rtcube &&
         post->dz_want == pre->dz_want && post->dz_src == pre->dz_src;
    /* no depth, display, self-copy or zb result */
    ok = ok && post->tex_dz == pre->tex_dz && post->tex_disp == pre->tex_disp &&
         post->tex_self == pre->tex_self && post->self_tgt == pre->self_tgt && post->tex_shd == pre->tex_shd;
    /* only this unit's bits */
    ok = ok && !((post->tex_sc ^ pre->tex_sc) & ~b) && !((post->tex_mip ^ pre->tex_mip) & ~b) &&
         !((post->tsm ^ pre->tsm) & ~b);
    for (int i = 0; ok && i < nexcl; i++)
        if (excl[i] && view->res == excl[i]) ok = 0;
    if (!ok) { m->refused++; return 0; }
    e->ctx = *ctx; e->cube_bit = cube_bit; e->rec_n = rec_n; memcpy(e->rec, rec, rec_n);
    e->view = *view;
    e->sc = (uint8_t)((post->tex_sc & ~pre->tex_sc) & b);
    e->mip = (uint8_t)((post->tex_mip & ~pre->tex_mip) & b);
    e->tex_rt = tex_rt;
    e->has_ts = (uint8_t)(((post->tsm & ~pre->tsm) & b) != 0);
    if (e->has_ts) memcpy(e->ts, ts, sizeof e->ts);
    e->valid = 1;
    m->kept++;
    return 1;
}

static inline void tum_reset(TumMemo* m)
{
    for (int u = 0; u < TUM_UNITS; u++) m->e[u].valid = 0;
}

#endif
