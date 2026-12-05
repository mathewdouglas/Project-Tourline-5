/* Fragment-constant patch observer (diagnostic; default off; private builds only, never in CMakeLists).
 * Correlates the walker's NV308A inline writes (gcm_2d_method, subchannel 4/5, methods 0x400-0x7FC) with the
 * fragment-program constant slots the renderer reads at draw record (vp_record_cb -> rsx_fp_collect_constants_to).
 * Both hooks run on the walker thread (checked: a second thread is counted in x_thread, and the run is invalid).
 *
 * Unit: a 16-byte span (EA >> 4) = one RSX fragment constant slot when aligned; words are its 4 components.
 * Per span: the last value each word got from an inline write (host copy of the data, no guest read), which words
 * an inline write has set since the last draw read the span ("pending"), and whether a draw ever read it as a slot.
 *
 * Inline write (one data word, before its store; mem = the guest word at that address just before the store, read
 * from the address the very next statement writes, so it cannot fault where the store would not):
 *   w_total, w_local/w_main     words, by destination DMA
 *   w_noop                      mem == data: the store changes nothing at that moment
 *   w_first                     first inline write seen to that word
 *   w_same / w_diff             data equal / not equal to the last inline write to that word
 *   w_foreign                   mem != the last inline write to that word: something else wrote it in between
 *   w_unread                    the word's previous inline value was never read by a draw (overwritten pending)
 *   w_noop_read                 noop, and the previous inline value had been read by a draw (no pending)
 *   w_slot / w_noslot           the span was / was not already read by some draw as a constant slot
 *   t_total                     transfers (word index 0); t_misalign: its address is not 16-byte aligned;
 *   t_wide                      words with index >= 4 (a transfer longer than one slot)
 *   t_base_prog                 the destination surface base equals the address of a program some draw used
 *   s_ivl / b_ivl               first touches of a span / surface base in this dump interval (distinct per interval)
 *   spans_w, spans_w_slot       distinct spans ever inline-written; of those, ever read as a slot
 * Draw (the bound program's ucode, parsed as the collector parses it, from the bytes it has just read):
 *   d_total, d_fail             draws; parses without an END within the bound
 *   d_misalign                  program address not 16-byte aligned (its slots then straddle spans)
 *   d_slots                     constant slots read; d_slot_w: of those, ever inline-written
 *   d_pend_words                pending words consumed (an inline value read for the first time)
 *   d_draws_pend                draws that consumed at least one pending word
 *   p_ivl                       first uses of a program address in this interval
 * Overflow: ovf_span, ovf_prog, ovf_base (a table full: that event is not classified; the run reports it). */
#ifndef GT5P_FKOBS_CORE_H
#define GT5P_FKOBS_CORE_H
#include <stdint.h>
#include <string.h>

#define FK_SPAN_BITS 20u
#define FK_PROG_BITS 16u
#define FK_PROBE 64u

typedef struct FkSpan { uint32_t key, val[4], epoch; uint8_t known, pend, slot, both; } FkSpan;
typedef struct FkKey { uint32_t key, epoch; } FkKey;

#define FK_COUNTERS(X) \
    X(w_total) X(w_local) X(w_main) X(w_noop) X(w_first) X(w_same) X(w_diff) X(w_foreign) X(w_unread) \
    X(w_noop_read) X(w_slot) X(w_noslot) X(t_total) X(t_misalign) X(t_wide) X(t_base_prog) X(s_ivl) X(b_ivl) \
    X(spans_w) X(spans_w_slot) X(d_total) X(d_fail) X(d_misalign) X(d_slots) X(d_slot_w) X(d_pend_words) \
    X(d_draws_pend) X(p_ivl) X(ovf_span) X(ovf_prog) X(ovf_base) X(x_thread)

typedef struct FkObs {
#define FK_DECL(n) uint64_t n;
    FK_COUNTERS(FK_DECL)
#undef FK_DECL
    uint32_t epoch;             /* bumped by the dump thread each interval (racy read is fine: per-interval counts) */
    FkSpan span[1u << FK_SPAN_BITS];
    FkKey prog[1u << FK_PROG_BITS];
    FkKey base[1u << FK_PROG_BITS];
} FkObs;

static inline uint32_t fk_hash(uint32_t k) { k ^= k >> 16; k *= 0x7FEB352Du; k ^= k >> 15; k *= 0x846CA68Bu; return k ^ (k >> 16); }

/* create = 0: lookup only. Returns NULL when absent (lookup) or the probe window is full (create; *ovf counted). */
static inline FkSpan* fk_span(FkObs* o, uint32_t ea, int create)
{
    const uint32_t key = (ea >> 4) + 1u, mask = (1u << FK_SPAN_BITS) - 1u;
    uint32_t i = fk_hash(key) & mask;
    for (uint32_t p = 0; p < FK_PROBE; p++, i = (i + 1u) & mask) {
        FkSpan* s = &o->span[i];
        if (s->key == key) return s;
        if (!s->key) {
            if (!create) return 0;
            memset(s, 0, sizeof *s); s->key = key; s->epoch = o->epoch - 1u;
            return s;
        }
    }
    if (create) o->ovf_span++;
    return 0;
}
static inline FkKey* fk_key(FkKey* t, uint32_t ea, int create, uint64_t* ovf, uint32_t epoch)
{
    const uint32_t key = ea + 1u, mask = (1u << FK_PROG_BITS) - 1u;
    uint32_t i = fk_hash(key) & mask;
    for (uint32_t p = 0; p < FK_PROBE; p++, i = (i + 1u) & mask) {
        if (t[i].key == key) return &t[i];
        if (!t[i].key) {
            if (!create) return 0;
            t[i].key = key; t[i].epoch = epoch - 1u;
            return &t[i];
        }
    }
    if (create) (*ovf)++;
    return 0;
}

/* One inline data word: base = destination surface EA, at = the word's EA, data = host-order value about to be
 * stored, mem = host-order guest word at `at` before the store, idx = word index in the transfer, local = DMA. */
static inline void fk_inline(FkObs* o, uint32_t base, uint32_t at, uint32_t data, uint32_t mem, uint32_t idx, int local)
{
    o->w_total++;
    if (local) o->w_local++; else o->w_main++;
    if (mem == data) o->w_noop++;
    if (idx == 0) {
        o->t_total++;
        if (at & 15u) o->t_misalign++;
        if (fk_key(o->prog, base, 0, &o->ovf_prog, o->epoch)) o->t_base_prog++;
        FkKey* b = fk_key(o->base, base, 1, &o->ovf_base, o->epoch);
        if (b && b->epoch != o->epoch) { b->epoch = o->epoch; o->b_ivl++; }
    }
    if (idx >= 4) o->t_wide++;
    FkSpan* s = fk_span(o, at, 1);
    if (!s) return;
    if (s->epoch != o->epoch) { s->epoch = o->epoch; o->s_ivl++; }
    if (!s->known) { o->spans_w++; if (s->slot && !s->both) { s->both = 1; o->spans_w_slot++; } }
    const uint32_t w = (at >> 2) & 3u;
    const uint8_t bit = (uint8_t)(1u << w);
    if (s->known & bit) {
        if (s->val[w] == data) o->w_same++; else o->w_diff++;
        if (mem != s->val[w]) o->w_foreign++;
        if (s->pend & bit) o->w_unread++;
        else if (mem == data) o->w_noop_read++;
    } else o->w_first++;
    if (s->slot) o->w_slot++; else o->w_noslot++;
    s->val[w] = data; s->known |= bit; s->pend |= bit;
}

static inline uint32_t fk_rd(const uint8_t* p)
{
    const uint32_t be = ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
    return (be << 16) | (be >> 16);
}

/* One draw: ea = the bound program's ucode EA (as the collector resolved it), u = the bytes the collector just read,
 * max = the collector's bound. Walks the program exactly as rsx_fp_collect_constants_to does. */
static inline void fk_draw(FkObs* o, uint32_t ea, const uint8_t* u, uint32_t max)
{
    o->d_total++;
    if (ea & 15u) o->d_misalign++;
    FkKey* p = fk_key(o->prog, ea, 1, &o->ovf_prog, o->epoch);
    if (p && p->epoch != o->epoch) { p->epoch = o->epoch; o->p_ivl++; }
    uint32_t off = 0, any = 0;
    while (off + 16u <= max) {
        const uint32_t w0 = fk_rd(u + off), w1 = fk_rd(u + off + 4), w2 = fk_rd(u + off + 8), w3 = fk_rd(u + off + 12);
        off += 16u;
        if ((w1 & 3u) == 2u || (w2 & 3u) == 2u || (w3 & 3u) == 2u) {
            if (off + 16u > max) break;
            o->d_slots++;
            FkSpan* s = fk_span(o, ea + off, 1);
            if (s) {
                if (!s->slot) { s->slot = 1; if (s->known && !s->both) { s->both = 1; o->spans_w_slot++; } }
                if (s->known) o->d_slot_w++;
                if (s->pend) {
                    o->d_pend_words += (uint64_t)((s->pend & 1) + ((s->pend >> 1) & 1) + ((s->pend >> 2) & 1) + ((s->pend >> 3) & 1));
                    s->pend = 0; any = 1;
                }
            }
            off += 16u;
        }
        if (w0 & 1u) { if (any) o->d_draws_pend++; return; }
    }
    if (any) o->d_draws_pend++;
    o->d_fail++;
}
#endif
