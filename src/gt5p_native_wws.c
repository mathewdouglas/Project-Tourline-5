/* The job manager's own work, natively.
 *
 * Every SPU job of GT5 runs under Sony's WWS job manager, a 12 KB SPU program that is the same in 01.04 and
 * 02.11 (LS 0xA00..0x3900). For each job it walks a small load program: find room in local store, reuse what the
 * job before already loaded, start the transfers. Then it runs the job, writes the outputs back, counts down the
 * job's dependencies and takes two interrupts to overlap all that with the job before. At a crowded Monza that was
 * about 22 million cycles a picture, 9% of the CPU time (docs/progress-gt5.md, 2026-12-26).
 *
 * The functions here take over whole pieces of it at their entry points ("spu_native_hooks" in
 * config/targets.json) and leave local store, the transfers and the atomics as the lifted code does, so any piece
 * can be on or off at any time. Not kept, because nothing reads them: the pieces' scratch registers, the upper
 * lanes of the manager's scalar variables, and where it keeps return addresses and saved registers meanwhile.
 * scripts/test/native_wws.py runs both on recorded and on altered states and compares.
 *
 * GT5P_NATIVE_WWSJOB=1 (default): on; 0: the lifted code; 3: follows GT5P_AB. GT5P_NATIVE_WWSJOB_MASK=<hex>: only these
 * pieces (WWS_* below). GT5P_WWS_REC=<file>: records states for the test.
 */
#include "spu_context.h"
#include "spu_helpers.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void spu_wrch(spu_context* ctx, uint32_t channel, u128 value);
u128 spu_rdch(spu_context* ctx, uint32_t channel);
uint32_t spu_rchcnt(spu_context* ctx, uint32_t channel);
uint32_t spu_mfc_tags_done(spu_context* ctx);          /* spu_channels.c: transfer groups with nothing pending */
extern int (*g_spu_native_irq)(spu_context* ctx);       /* spu_drain.c: asked before an interrupt is taken */
void gt5p_car_gate_kick(spu_context* ctx);             /* gt5p_car_gate.cpp: the hooks inside the pieces taken over */
void gt5p_car_gate_begin(spu_context* ctx);
void gt5p_car_gate_claim(spu_context* ctx);
void gt5p_car_gate_body(spu_context* ctx);
void gt5p_car_gate_body_end(spu_context* ctx);
int gt5p_car_gate_entry(spu_context* ctx, int fused);
int gt5p_car_gate_pass(spu_context* ctx, int fused);
extern volatile int g_ps3_ab;
#include "ps3emu/chainrec.h"

enum { WWS_POLL = 1, WWS_LOAD = 2, WWS_SAVE = 4, WWS_DONE = 8, WWS_IRQ = 16, WWS_RETURN = 32,
       WWS_CLAIM = 64, WWS_LAUNCH = 128, WWS_MAIN = 256, WWS_ALL = 511 };

/* Variables of the manager in local store */
enum {
    LS_JOBMARK = 0x1230,        /* 256 bits, one per KB: a transfer to that KB is under way */
    LS_OUTMARK = 0x1250,        /* ... it holds output that is not written back yet */
    LS_BUFMARK = 0x1270,        /* ... it belongs to a buffer */
    LS_TAGS = 0x1290, LS_STATE = 0x12A0, LS_RUNNING = 0x12B0, LS_SLOT_NEXT = 0x12C0, LS_SLOT_LOAD = 0x12D0, LS_SLOT_RUN = 0x12E0,
    LS_SLOT_SAVE = 0x12F0, LS_SLOT_LAST = 0x1300, LS_PARTS = 0x13B0, LS_PARTS_LEFT = 0x13C0, LS_AGE = 0x13E0,
    LS_BUFFERS = 0xDF0,         /* 3 slots x 16 buffers: first KB, KB each, count (bit 7: reserved), first part */
    LS_PART = 0xEB0,            /* 3 slots x 32 parts: flags and size, address */
    LS_PARTMAP = 0x11B0,        /* part of a buffer -> which of its places it took */
    LS_SLOTS = 0x1440           /* 3 slots x 32 bytes: list, parts, job index, dependencies */
};
#define P_FREE    0x80000000u
#define P_OUTPUT  0x40000000u
#define P_WRITE   0x20000000u
#define P_HANDED  0x10000000u
#define P_SHARED  0x08000000u

static inline uint32_t rd32(const uint8_t* p) { uint32_t v; memcpy(&v, p, 4); return __builtin_bswap32(v); }
static inline void wr32(uint8_t* p, uint32_t v) { v = __builtin_bswap32(v); memcpy(p, &v, 4); }
static inline uint32_t rd16(const uint8_t* p) { return (uint32_t)p[0] << 8 | p[1]; }
static inline void wr16(uint8_t* p, uint32_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static inline void wrsplat(uint8_t* p, uint32_t v) { wr32(p, v); wr32(p + 4, v); wr32(p + 8, v); wr32(p + 12, v); }
static inline u128 pref(uint32_t v) { u128 r; memset(&r, 0, sizeof r); r._u32[0] = v; return r; }
static inline u128 splat(uint32_t v) { u128 r; r._u32[0] = r._u32[1] = r._u32[2] = r._u32[3] = v; return r; }

/* ---- 256 marks, first KB first ---- */
typedef unsigned __int128 m128;
typedef struct { m128 lo, hi; } marks;
static inline m128 rdm(const uint8_t* p)
{
    uint64_t a, b; memcpy(&a, p, 8); memcpy(&b, p + 8, 8);
    return (m128)__builtin_bswap64(a) << 64 | __builtin_bswap64(b);
}
static inline void wrm(uint8_t* p, m128 v)
{
    uint64_t a = __builtin_bswap64((uint64_t)(v >> 64)), b = __builtin_bswap64((uint64_t)v);
    memcpy(p, &a, 8); memcpy(p + 8, &b, 8);
}
/* Shifts as the SPU counts them: whole bytes modulo 32, 16 and more give nothing. */
static inline m128 up(uint32_t c) { const uint32_t n = (c >> 3) & 31; return n >= 16 ? 0 : ~(m128)0 << (n * 8 + (c & 7)); }
static inline m128 down(uint32_t c)
{
    const uint32_t n = (0u - (uint32_t)((int32_t)(7 - c) >> 3)) & 31;
    return n >= 16 ? 0 : ~(m128)0 >> (n * 8 + (c & 7));
}
static inline uint32_t atleast0(uint32_t v) { return (int32_t)v > -1 ? v : 0; }
static inline marks marks_for(uint32_t first, uint32_t count)      /* 0x28C0 */
{
    const uint32_t end = first + count;
    marks m;
    m.lo = down(first) & up(atleast0(128 - end));
    m.hi = down(atleast0(first - 128)) & up(256 - end);
    return m;
}
static inline marks rdmarks(const uint8_t* p) { marks m; m.lo = rdm(p); m.hi = rdm(p + 16); return m; }
static inline int meets(marks a, marks b) { return ((a.lo & b.lo) | (a.hi & b.hi)) != 0; }
static inline void set_marks(uint8_t* p, marks m) { wrm(p, rdm(p) | m.lo); wrm(p + 16, rdm(p + 16) | m.hi); }
static inline void clear_marks(uint8_t* p, marks m) { wrm(p, rdm(p) & ~m.lo); wrm(p + 16, rdm(p + 16) & ~m.hi); }

/* ---- transfers ---- */
static inline void mfc(spu_context* c, uint32_t cmd, uint32_t lsa, uint32_t ea, uint32_t size, uint32_t tag)
{
    c->mfc_lsa = lsa; c->mfc_eal = ea; c->mfc_size = size; c->mfc_tag = tag & 31u;
    (spu_wrch)(c, MFC_Cmd, pref(cmd));
}
/* 0x22C0: are these transfer groups done? Leaves the channels as the two updates there do. */
static inline int tags_done(spu_context* c, uint32_t mask)
{
    c->mfc_tag_mask = mask;
    c->mfc_tag_status = spu_mfc_tags_done(c) & mask;
    return c->mfc_tag_status == mask;
}
/* 0x2854: a list of nothing with a stop in it: an interrupt once the group's transfers are done */
static void notify(spu_context* c, uint32_t tag) { mfc(c, 0x45, 0, 0x1520, 16, tag); }
static inline uint32_t atomic(spu_context* c, uint32_t cmd, uint32_t lsa, uint32_t ea)
{
    c->mfc_lsa = lsa; c->mfc_eal = ea;
    (spu_wrch)(c, MFC_Cmd, pref(cmd));
    return spu_rdch(c, MFC_RdAtomicStat)._u32[0];
}

/* Where part `place` of a buffer lies */
static inline uint32_t place_kb(uint32_t buf, uint32_t place)
{
    return (uint32_t)((int32_t)(int16_t)place * (int32_t)((buf >> 16) & 255)) + (buf >> 24);
}
static inline uint32_t tagbit(uint32_t t) { return 1u << t; }
static inline void tag_free(uint8_t* ls, uint32_t t) { wr32(ls + LS_TAGS, rd32(ls + LS_TAGS) & ~tagbit(t)); }   /* 0x1670 */

/* 0x29B8: a part whose output must be written before its place is used again. 1: done and given up */
static int write_back(spu_context* c, uint32_t at, uint32_t w0, uint32_t w1, uint32_t buf, uint32_t kb, uint32_t tag)
{
    uint8_t* ls = c->ls;
    if (w0 & P_WRITE) {
        uint32_t lsa = kb << 10, ea = w1 & ~15u, left = (w0 >> 4) & 0x3FFF0u;
        do {
            const uint32_t n = left > 0x4000u ? 0x4000u : left;
            mfc(c, 0x20, lsa, ea, n, tag);
            left -= n; lsa += n; ea += n;
            left &= 0x3FFF0u;
        } while (left);
        wr32(ls + at, w0 & ~P_WRITE); wr32(ls + at + 4, w1 & ~P_WRITE);   /* the manager clears the bit in both words */
        return 0;
    }
    const uint32_t t = (w0 >> 22) & 31u;
    if (t) {
        if (!tags_done(c, tagbit(t))) return 0;
        tag_free(ls, t);
    }
    wr32(ls + at, 0); wr32(ls + at + 4, w1);
    clear_marks(ls + LS_OUTMARK, marks_for(kb, (buf >> 16) & 255));
    return 1;
}

/* 0x1B08: the load program of a job. It is walked from its start again until everything in it is done;
 * steps that are done are blanked. 1: the job can run */
static int load_program(spu_context* c, uint32_t prev, uint32_t cur, uint32_t prog)
{
    uint8_t* const ls = c->ls;
    const uint32_t tag_in = rd32(ls + LS_SLOT_LOAD) == cur ? 1u : 2u;
    uint32_t at = prog, ok = 1, waits = 0;
    for (;;) {
        const uint32_t op = at & 0x3FFF8u, w0 = rd32(ls + op), w1 = rd32(ls + op + 4);
        at += 8;
        if (!w0) continue;
        const uint32_t kind = (w0 >> 9) & 7u;
        if (kind == 7) return (int)ok;
        const uint32_t nbuf = (w0 >> 5) & 15u, part = w0 & 31u;
        const uint32_t bufat = LS_BUFFERS + cur * 64 + nbuf * 4, buf = rd32(ls + bufat);
        const uint32_t kbs = (buf >> 16) & 255, count = (buf >> 8) & 127, first = buf & 255;
        const uint32_t mapat = LS_PARTMAP + first + part, parts = LS_PART + first * 8;
        uint32_t place = ls[mapat & 0x3FFFFu], kb = kbs * place + (buf >> 24), pat = parts + place * 8;
        const uint32_t slot = LS_SLOTS + cur * 32;

        if (kind == 1) {                                /* reserve a buffer */
            const uint32_t each = (w1 >> 16) & 255, num = (w1 >> 8) & 255, n = num & 127;
            const marks m = marks_for(w1 >> 24, each * num);
            if (meets(m, rdmarks(ls + LS_BUFMARK))) { ok = 0; continue; }
            const uint32_t from = rd32(ls + LS_PARTS);
            wr32(ls + bufat, (w1 & 0xFFFFFF00u) | 0x8000u | (from & 255u));
            wr32(ls + op, 0); wr32(ls + op + 4, 0);
            set_marks(ls + LS_BUFMARK, m);
            wr32(ls + LS_PARTS, from + n);
            wr32(ls + LS_PARTS_LEFT, rd32(ls + LS_PARTS_LEFT) - n);
            for (uint32_t i = 0; i < n; i++) {
                const uint32_t p = (LS_PART + (from + i) * 8) & 0x3FFF8u;
                wr32(ls + p, P_FREE); wr32(ls + p + 4, nbuf);
            }
            continue;
        }
        if (kind == 2) {                                /* a part: reuse, find room, write back what is in the way, load */
            uint32_t e0, e1 = 0; int shared = 0;
            if (!(w0 & 0x10000u)) {
                if (!buf) { ok = 0; continue; }
                const uint32_t old = rd32(ls + LS_BUFFERS + prev * 64 + nbuf * 4), was = LS_PART + (old & 255) * 8;
                const int same = (old >> 16) == (buf >> 16);
                uint32_t i = 0;
                if ((w0 & 0x8000u) && same)             /* the job before has it at the same place */
                    for (; i < count; i++) {
                        const uint32_t p0 = rd32(ls + was + i * 8), p1 = rd32(ls + was + i * 8 + 4);
                        if ((p0 & P_OUTPUT) && (rd32(ls + parts + i * 8) & P_FREE) && (p1 ^ w1) <= 15u &&
                            ((w0 >> 18) & 0x3FFFu) <= ((p0 >> 8) & 0x3FFFu)) {
                            wr32(ls + was + i * 8, (p0 & ~0x6FC00000u) | P_HANDED);
                            e0 = p0 | P_SHARED; e1 = p1; shared = 1;
                            break;
                        }
                    }
                if (shared) {
                    place = i;
                } else {                                /* the best free place: nothing to wait for, longest unused */
                    const uint32_t age = rd32(ls + LS_AGE), had = (old >> 8) & 127;
                    const marks busy = rdmarks(ls + LS_JOBMARK), out = rdmarks(ls + LS_OUTMARK);
                    uint32_t best = 0; place = 0;
                    for (i = 0; i < count; i++) {
                        const uint32_t f0 = rd32(ls + parts + i * 8);
                        e1 = rd32(ls + parts + i * 8 + 4);
                        if (!(f0 & P_FREE)) continue;
                        const marks m = marks_for(kbs * i + (buf >> 24), kbs);
                        const int wet = meets(m, out);
                        uint32_t v = ((had > i ? age - f0 : ~0u) & 255u) | 0x10000000u | (wet ? 0 : 0x20000000u);
                        if (same) v ^= rd32(ls + was + i * 8) & P_OUTPUT;
                        if ((int32_t)v > (int32_t)best && !meets(m, busy) && !(waits && wet)) { best = v; place = i; }
                    }
                    if (!best) { ok = 0; continue; }
                }
                kb = kbs * place + (buf >> 24); pat = parts + place * 8;
            } else e1 = rd32(ls + pat + 4);
            if (!shared) {
                const uint32_t pslot = LS_SLOTS + prev * 32;
                e0 = P_SHARED;
                if (rd16(ls + pslot + 6)) {             /* outputs of the job before that lie here, or are this data */
                    const int32_t end = (int32_t)rd16(ls + pslot + 4);
                    int pending = 0, held = 0;
                    for (int32_t j = (int32_t)(prev * 32), k = 0; end > j; j++, k++) {
                        const uint32_t oat = LS_PART + prev * 256 + (uint32_t)k * 8;
                        const uint32_t p0 = rd32(ls + (oat & 0x3FFFFu)), p1 = rd32(ls + ((oat + 4) & 0x3FFFFu));
                        if (!(p0 & P_OUTPUT)) continue;
                        const int other = (p1 ^ w1) > 15u;
                        if ((p0 & P_SHARED) && !other) { held = 1; break; }
                        const uint32_t b = rd32(ls + LS_BUFFERS + prev * 64 + (p1 & 15u) * 4);
                        const uint32_t o = place_kb(b, (uint32_t)j - (b & 255));
                        if (other && !((int32_t)(kb + kbs) > (int32_t)o && (int32_t)(o + ((b >> 16) & 255)) > (int32_t)kb)) continue;
                        if (!write_back(c, oat, p0, p1, b, o, tag_in + 2)) pending = 1;
                        waits = (uint32_t)pending;
                    }
                    if (held) { ok = 0; continue; }
                    if (pending) {                      /* the place is taken; go on once they are written */
                        wr32(ls + op, w0 | 0x10000u);
                        wr32(ls + pat, e0); wr32(ls + pat + 4, e1);
                        ls[mapat & 0x3FFFFu] = (uint8_t)place;
                        ok = 0; continue;
                    }
                }
                e1 = (w1 & ~15u) | (e1 & 15u);
                e0 |= (w0 >> 10) & 0x3FFF00u;
                if (w0 & 0x8000u) {
                    if (!tags_done(c, 0x20)) { ok = 0; continue; }
                    uint32_t left = (e0 & 0x3FFF00u) >> 4, ea = e1 & ~15u, lsa = kb << 10;
                    if (w0 & 0x4000u) {                 /* through a list, which goes to the end of the place */
                        const uint32_t list = ((kb + kbs) << 10) - left - ((w1 & 7u) << 4);
                        mfc(c, 0x40, list, ea, left, tag_in);
                        mfc(c, 0x45, lsa, list, left, tag_in);
                    } else {
                        int last;
                        do {
                            last = 0x4000 > (int32_t)left;
                            const uint32_t n = last ? left : 0x4000u;
                            mfc(c, 0x40, lsa, ea, n, tag_in);
                            left -= 0x4000u; lsa += n; ea += n;
                        } while (!last);
                    }
                }
            }
            const uint32_t use = (w0 & 0x3000u) << 17;
            e0 = (e0 & ~0x600000FFu) | use | (rd32(ls + LS_AGE) & 255u);
            if (use) wr16(ls + slot + 6, 0xFFFF);
            wr32(ls + pat, e0); wr32(ls + pat + 4, e1);
            wr32(ls + op, 0); wr32(ls + op + 4, 0);
            ls[mapat & 0x3FFFFu] = (uint8_t)place;
            const marks m = marks_for(kb, kbs);
            set_marks(ls + LS_JOBMARK, m);
            if (use) set_marks(ls + LS_OUTMARK, m); else clear_marks(ls + LS_OUTMARK, m);
            continue;
        }
        if (kind == 3) {                                /* give buffers up */
            if (!ok) continue;
            wr32(ls + op, 0); wr32(ls + op + 4, 0);
            uint32_t left = w1;
            do {
                const uint32_t i = left ? 31u - (uint32_t)__builtin_clz(left) : ~0u;
                const uint32_t a = LS_BUFFERS + cur * 64 + i * 4, b = rd32(ls + a);
                if (left) left &= ~(1u << i);
                clear_marks(ls + LS_BUFMARK, marks_for(b >> 24, ((b >> 16) & 255) * ((b >> 8) & 127)));
                wr32(ls + a, b & ~0x8000u);
            } while (left);
            continue;
        }
        if (kind == 4) {                                /* a counter to count down when the job is done */
            const uint32_t n = rd32(ls + slot + 12);
            wr32(ls + op, 0); wr32(ls + op + 4, 0);
            wr32(ls + slot + 12, n + 1);
            wr32(ls + slot + 16 + ((n * 4) & 12u), w1);
            continue;
        }
        if (kind == 5) {                                /* the end: where the job's code and data are */
            if (waits) notify(c, 3);
            if (!ok) return 0;
            wrsplat(ls + 0x1310, bufat);
            wrsplat(ls + 0x1320, kb << 10);
            wrsplat(ls + 0x1350, at + (at & 8u));
            for (int i = 0; i < 4; i++) wr32(ls + 0x13D0 + i * 4, rd32(ls + 0x1420 + i * 4) >> 28);
            return 1;
        }
        return (int)ok;
    }
}

/* 0x2DA0: go on with the next job's load program */
static void load_next(spu_context* c)
{
    uint8_t* const ls = c->ls;
    if (!tags_done(c, 8)) return;
    const uint32_t cur = rd32(ls + LS_SLOT_LOAD);
    if (load_program(c, cur ? cur - 1 : 2, cur, 0xC00)) wrsplat(ls + LS_STATE, 3);
}

/* 0x2AB0: write the outputs of the job that ran last */
static int save_last(spu_context* c)
{
    uint8_t* const ls = c->ls;
    const uint32_t s = rd32(ls + LS_SLOT_LAST), slot = (LS_SLOTS + s * 32) & 0x3FFF0u;
    if (!rd16(ls + slot + 6)) return -1;
    const uint32_t end = rd16(ls + slot + 4);
    int any = 0;
    uint32_t i = s * 32, at = LS_PART + s * 256;
    do {
        const uint32_t p0 = rd32(ls + (at & 0x3FFFFu)), p1 = rd32(ls + ((at + 4) & 0x3FFFFu));
        if (p0 & P_OUTPUT) {
            const uint32_t b = rd32(ls + LS_BUFFERS + s * 64 + (p1 & 15u) * 4);
            write_back(c, at & 0x3FFFFu, p0, p1, b, place_kb(b, i - (b & 255)), 5);
            any = 1;
        }
        i++; at += 8;
    } while ((i & 0xFFFFu) != end);
    if (!any) return -1;
    notify(c, 5);
    return 0x45;
}

/* 0x3820, 0x3790: how many SPUs a workload may have; what it was. if_zero: only when that is 0 */
static uint32_t ready_store(spu_context* c, uint32_t wid, uint32_t v, int if_zero)
{
    uint8_t* const b = c->ls + 0x100 + (wid & 15u);
    const uint32_t hi = rd32(c->ls + 0x1C0), ea = rd32(c->ls + 0x1C4);
    uint32_t was;
    do {
        c->mfc_eah = hi; c->mfc_size = 128; c->mfc_tag = 0;
        atomic(c, 0xD0, 0x100, ea);
        was = *b;
        if (if_zero && was) return was;
        *b = (uint8_t)v;
    } while (atomic(c, 0xB4, 0x100, ea));
    return was;
}
/* 0x2560: one job fewer to wait for; at zero the jobs behind it may start */
static void count_down(spu_context* c, uint32_t ea)
{
    uint8_t* const l = c->ls + 0x80;
    const uint32_t o = ea & 127u;
    uint32_t v, wid, n;
    do {
        atomic(c, 0xD0, 0x80, ea & ~127u);
        v = rd16(l + o); wid = l[(o & ~15u) | ((o + 2) & 15u)]; n = l[(o & ~15u) | ((o + 3) & 15u)];
        wr16(l + o, v - 1);
    } while (atomic(c, 0xB4, 0x80, ea & ~127u) & 1u);
    if (v != 1) return;
    wrsplat(c->ls + 0x1540, 0);
    if (n) ready_store(c, wid, n, 0);
}

/* 0x3350: is the job that ran last done with everything? Then its slot is free, its list moves on and what
 * depends on it is told. */
static int job_done(spu_context* c)
{
    uint8_t* const ls = c->ls;
    const uint32_t s = rd32(ls + LS_SLOT_SAVE), slot = (LS_SLOTS + s * 32) & 0x3FFF0u;
    const uint32_t hdq = rd32(ls + slot), ndep = rd32(ls + slot + 12);
    const int32_t end = (int16_t)rd16(ls + slot + 4);
    int left = 0, out = 0;
    for (int32_t i = (int32_t)(s * 32), k = 0; end > i; i++, k++) {
        uint8_t* const p = ls + ((LS_PART + s * 256 + (uint32_t)k * 8) & 0x3FFF8u);
        const uint32_t p0 = rd32(p), now = p0 & ~P_SHARED;
        if (!p0) continue;
        if ((int32_t)p0 < 0) { wr32(p, 0); continue; }
        if (now & P_OUTPUT) out = 1;
        if (p0 & P_SHARED) {                            /* 0x2E60: its transfer done? */
            const uint32_t t = (p0 >> 22) & 31u, b = rd32(ls + LS_BUFFERS + s * 64 + (rd32(p + 4) & 15u) * 4);
            if (t) {
                if (!tags_done(c, tagbit(t))) { left = 1; continue; }
                if (!(p0 & P_OUTPUT)) tag_free(ls, t);
            }
            clear_marks(ls + LS_JOBMARK, marks_for(place_kb(b, (uint32_t)i - (b & 255)), (b >> 16) & 255));
            wr32(p, now);
        }
        if (!(now & P_OUTPUT)) wr32(p, 0);
    }
    c->gpr[0] = splat(s * 32);
    gt5p_car_gate_kick(c);
    if (!out) wr16(ls + slot + 6, 0);
    if (left) return 0;
    wr32(ls + slot, 0); wr32(ls + slot + 8, 0xFFFFu); wr32(ls + slot + 12, 0);
    memset(ls + LS_SLOT_SAVE, 0xFF, 16); wr32(ls + LS_SLOT_SAVE + 4, 0);

    uint32_t dep[4], first = 0xFFFFu;                   /* the first job of this list that is still on this SPU */
    for (int k = 0; k < 4; k++) dep[k] = rd32(ls + slot + 16 + k * 4);
    for (int k = 0; k < 3; k++) {
        const uint8_t* o = ls + LS_SLOTS + k * 32;
        if (rd32(o) == hdq && (int32_t)rd32(o + 8) < (int32_t)first) first = rd32(o + 8);
    }
    const uint32_t cell = 0xC0 + (hdq & 3u) * 16 + ((rd32(ls + 0x1330) * 2 + 4) & 14u);
    do {
        atomic(c, 0xD0, 0x80, hdq & ~127u);
        wr16(ls + cell, first);
    } while (atomic(c, 0xB4, 0x80, hdq & ~127u) & 1u);
    if (ndep) {
        if (dep[0]) count_down(c, dep[0]);
        if (ndep != 1) {
            if (dep[1]) count_down(c, dep[1]);
            if (ndep != 2) {
                if (dep[2]) count_down(c, dep[2]);
                if (ndep != 3 && dep[3]) count_down(c, dep[3]);
            }
        }
    }
    return -1;
}

/* 0x22F0: a transfer group reached the stop in its list */
static void interrupt(spu_context* c)
{
    uint8_t* const ls = c->ls;
    (spu_wrch)(c, SPU_WrEventAck, spu_rdch(c, SPU_RdEventStat));
    const uint32_t state = rd32(ls + LS_STATE);
    if (!spu_rchcnt(c, MFC_RdListStallStat)) return;
    const uint32_t stops = spu_rdch(c, MFC_RdListStallStat)._u32[0];
    uint32_t m = stops;
    do {
        const uint32_t t = m ? 31u - (uint32_t)__builtin_clz(m) : ~0u;
        if (m) m ^= 1u << t;
        (spu_wrch)(c, MFC_WrListStallAck, pref(t));
    } while (m);
    if (((state >> 16) == 1 || (state & 0xFFFFu) == 1) && (stops & 1)) wrsplat(ls + LS_STATE, 2);
    if (stops & 8) while (!tags_done(c, 8)) {}
    if (stops & 32) { while (!tags_done(c, 32)) {} save_last(c); }
    if ((stops & 64) && (int32_t)rd32(ls + LS_SLOT_SAVE) >= 0) while (!job_done(c)) {}
    if ((rd32(ls + LS_STATE) & 0xFFFFu) == 2) load_next(c);
}

/* 0x3298: the job's code has returned */
static void job_returned(spu_context* c)
{
    uint8_t* const ls = c->ls;
    u128 s; memcpy(&s, ls + LS_SLOT_RUN, 16);
    memset(ls + LS_SLOT_RUN, 0xFF, 16);
    memcpy(ls + LS_SLOT_LAST, &s, 16);
    memset(ls + LS_RUNNING, 0, 16);
    memcpy(ls + LS_SLOT_SAVE, &s, 16);
    uint8_t* p = ls + ((LS_BUFFERS + rd32(ls + LS_SLOT_LAST) * 64) & 0x3FFFFu);
    for (int i = 0; i < 16; i++, p += 4) {
        const uint32_t b = rd32(p);
        if (!(b & 0x8000u)) continue;
        wr32(p, b & ~0x8000u);
        clear_marks(ls + LS_BUFMARK, marks_for(b >> 24, ((b >> 16) & 255) * ((b >> 8) & 127)));
    }
    if (job_done(c) && (rd32(ls + LS_STATE) & 0xFFFFu) == 2) load_next(c);
}

/* 0x23A8: the next entry of the workload's list. A job (1), or nothing for now (0); a counter that must be zero
 * first (2), a step (3) and the way to another list (4) are gone past here. Returns its first word. */
static uint32_t next_entry(spu_context* c)
{
    uint8_t* const ls = c->ls; uint8_t* const l = ls + 0x80;
    const uint32_t hd = rd32(ls + 0x13F0), num = rd32(ls + 0x1330);
    for (;;) {
        atomic(c, 0xD0, 0x80, hd);
        const uint32_t q = rd32(l + 8);
        uint8_t* const row = ls + ((0xC0 + q * 16) & 0x3FFF0u);
        const uint32_t at = rd16(row + 2), high = rd16(row), mine = rd16(row + ((num * 2 + 4) & 14u));
        const uint32_t ea = rd32(l + 0x30 + ((q * 4) & 12u)) + at * 8;
        const int stale = rd32(ls + 0x14BC) != rd32(l + 12) || rd32(ls + 0x14A0) != (ea & ~127u);
        c->gpr[4] = pref(at);
        memcpy(ls + 0x1430, l + 8, 8); memcpy(ls + 0x1438, l, 8);
        wrsplat(ls + 0x1410, 0); wr32(ls + 0x1410, at);
        if (stale) {                                    /* 16 entries at a time */
            mfc(c, 0x40, 0xD00, ea & ~127u, 128, 8);
            while (!tags_done(c, 256)) {}
            wrsplat(ls + 0x14A0, ea & ~127u);
            memcpy(ls + 0x14B0, l, 16);
        }
        c->gpr[5] = pref(q);
        uint8_t* const e = ls + 0xD00 + (ea & 120u);
        const int gated = gt5p_car_gate_entry(c, 0) > 0;
        const uint32_t type = rd16(e + 2), w1 = rd32(e + 4);
        const uint32_t next = (at + 1) & 0xFFFFu;
        int stop = gated || !type;
        if (gated) wrsplat(ls + 0x1420, 0);
        else { memcpy(ls + 0x1420, e, 8); memcpy(ls + 0x1428, ls + 0xD00 + ((ea & 120u) ^ 8u), 8); }
        if (!stop && type != 1 && type != 3 && type != 4) {
            c->gpr[62] = pref(w1);
            if (gt5p_car_gate_pass(c, 0) <= 0 && rd32(ls + 0x14D0) != w1) {
                wrsplat(ls + 0x14D0, w1);
                mfc(c, 0x40, 0x14C0, w1 & ~15u, 16, 8);
                while (!tags_done(c, 256)) {}
                if (rd16(ls + 0x14C0 + (w1 & 15u))) { wrsplat(ls + 0x1420, 0); stop = 1; }
            }
        }
        if (stop) { wrsplat(ls + 0x14A0, 0); wrsplat(ls + 0x14D0, 0); return rd32(ls + 0x1420); }
        if (type == 4) { wr32(l + 8, w1); wr32(l + 12, rd32(l + 12) - 1); }
        wr16(row, high > next ? high : next); wr16(row + 2, next);
        if (type == 1) wr16(row + ((num * 2 + 4) & 14u), mine > at ? at : mine);
        if ((atomic(c, 0xB4, 0x80, hd) & 1u) || type != 1) continue;
        wrsplat(ls + 0x14D0, 0);
        return rd32(ls + 0x1420);
    }
}

/* 0x3020: take the next job into a free slot and fetch its load program. With nothing to do the workload asks for
 * no SPU; if a job came just then, for as many as before. */
static void claim(spu_context* c)
{
    uint8_t* const ls = c->ls;
    if (!(next_entry(c) & 0xFFFFu)) {
        const uint32_t wid = rd32(ls + 0x1400);
        wrsplat(ls + 0x1540, 0);
        const uint32_t was = ready_store(c, wid, 0, 0);
        wrsplat(ls + 0x14F0, was);
        if (next_entry(c) & 0xFFFFu) ready_store(c, wid, was, 1);
    }
    gt5p_car_gate_claim(c);
    const uint32_t w0 = rd32(ls + 0x1420);
    if ((w0 & 0xFFFFu) != 1) return;
    const uint32_t s = rd32(ls + LS_SLOT_NEXT);
    uint8_t* const slot = ls + ((LS_SLOTS + s * 32) & 0x3FFF0u);
    memcpy(ls + LS_STATE, ls + 0x1420, 16);
    wrsplat(ls + LS_PARTS_LEFT, 32); wrsplat(ls + LS_PARTS, s * 32);
    memcpy(ls + LS_SLOT_LOAD, ls + LS_SLOT_NEXT, 16);
    wrsplat(ls + LS_SLOT_NEXT, s + 1 > 2u ? 0 : s + 1);
    wrsplat(ls + LS_AGE, rd32(ls + LS_AGE) + 1);
    wr32(slot, rd32(ls + 0x13F0) | rd32(ls + 0x1430)); wr32(slot + 4, 0); wr32(slot + 8, rd32(ls + 0x1410)); wr32(slot + 12, 0);
    mfc(c, 0x40, 0xC00, rd32(ls + 0x1424), (w0 >> 16) & 511u, 0);
    notify(c, 0);
    memset(ls + ((LS_BUFFERS + s * 64) & 0x3FFF0u), 0, 64);
    memset(ls + ((LS_PART + s * 256) & 0x3FFF0u), 0, 256);
    memset(ls + ((LS_PARTMAP + s * 32) & 0x3FFF0u), 0xFF, 32);
}

/* 0x31B0: run the job whose slot is loaded */
static void launch(spu_context* c)
{
    uint8_t* const ls = c->ls;
    gt5p_car_gate_begin(c); gt5p_car_gate_body(c);
    const uint32_t s = rd32(ls + LS_SLOT_LOAD), code = rd32(ls + 0x1320);
    const uint8_t* const head = ls + (code & 0x3FFF0u);
    wrsplat(ls + LS_RUNNING, 1);
    memcpy(ls + LS_SLOT_RUN, ls + LS_SLOT_LOAD, 16);
    memset(ls + LS_SLOT_LOAD, 0xFF, 16);
    memset(ls + LS_STATE, 0, 16); wr32(ls + LS_STATE + 4, ~0u);
    memcpy(ls + 0x1390, ls + 0xDC0, 16);
    const uint8_t* const slot = ls + ((LS_SLOTS + s * 32) & 0x3FFF0u);
    memcpy(ls + 0x13A0, slot, 16);
    for (int i = 0; i < 4; i++) {
        const uint32_t w = rd32(ls + 0x1400 + i * 4);
        wr32(ls + 0x1340 + i * 4, (w << 16 | w >> 16) | rd32(slot + ((i * 4 + 8) & 15)));
    }
    wr16(ls + 0x160E, code >> 2);                       /* names for a trace: the job's code */
    for (int i = 0; i < 4; i++) { const uint32_t w = rd32(head + i * 4); wr16(ls + 0x1618 + i * 2, (w << 7 | w >> 25) >> 16); }
    const uint32_t entry = rd32(head + 16) + code;
    c->gpr[3] = splat(0x1330); c->gpr[4] = spu_ls_read128(c, 0x13D0); c->gpr[5] = splat(entry);
    c->gpr[0] = spu_link(0x3280);
    const int32_t image = (int32_t)c->image_id; const uint32_t ret = c->drain_ret_pc;
    c->int_enable = 1; c->pc = entry;
    c->host_depth++; spu_indirect_branch(c); spu_drain_call(c, 0x3280); c->host_depth--;
    spu_img_restore(c, image); c->drain_ret_pc = ret;
    c->mfc_tag = 7;
}
/* The manager can write a trace of what it does; then the lifted code does all of it. */
static inline int traced(const spu_context* c) { return rd32(c->ls + 0xDD0) || c->ls[0x175] == 1; }

/* Between two steps with interrupts on: the one that waits, unless the runtime wants it later (SPU_SN_DEFER) */
extern SPU_THREAD_LOCAL void* g_sn_defer_ctx; extern SPU_THREAD_LOCAL unsigned g_sn_defer;
static void serve(spu_context* c)
{
    if (!(c->event_status & c->event_mask)) return;
    if (g_sn_defer && g_sn_defer_ctx == (void*)c) { if (--g_sn_defer == 0) g_sn_defer_ctx = 0; return; }
    c->int_enable = 0;
    interrupt(c);
    c->int_enable = 1;
}
static void window(spu_context* c) { c->int_enable = 1; serve(c); c->int_enable = 0; }      /* 0x2CE0 */

/* 0x2C10: job after job, until the list has nothing. One job is loaded while another runs and a third is saved. */
static void main_loop(spu_context* c)
{
    uint8_t* const ls = c->ls;
    #define STATE() (rd32(ls + LS_STATE) & 0xFFFFu)
    #define SAVING() ((int32_t)rd32(ls + LS_SLOT_SAVE) >= 0)
    for (;;) {
        if (!STATE()) {
            if ((int32_t)rd32(ls + LS_SLOT_NEXT) >= 0) claim(c);
            if (c->int_enable) serve(c);
            if (!STATE()) {
                while (SAVING()) { job_done(c); if (SAVING()) window(c); }
                save_last(c);
                do window(c); while (!tags_done(c, 32));
                window(c);
                return;
            }
        }
        for (;;) {
            if (SAVING()) job_done(c);
            if (STATE() == 2) load_next(c);
            if (STATE() == 3 && tags_done(c, 2)) break;
            window(c);
        }
        launch(c);
        for (;;) {
            if (SAVING()) job_done(c);
            const int busy = SAVING();
            if (tags_done(c, 32) && !busy) break;
            window(c);
        }
        gt5p_car_gate_body_end(c);
        job_returned(c);
        if (c->int_enable) serve(c);
    }
    #undef STATE
    #undef SAVING
}

/* ---- the hooks ---- */
static int s_mode = -1, s_mask = WWS_ALL;
static FILE* s_rec;
static int native_irq(spu_context* c);
static int mode_init(void)
{
    const char* m = getenv("GT5P_NATIVE_WWSJOB_MASK"); if (m && *m) s_mask = (int)strtoul(m, 0, 16);
    const char* r = getenv("GT5P_WWS_REC"); if (r && *r) s_rec = fopen(r, "wb");
    const char* e = getenv("GT5P_NATIVE_WWSJOB");
    s_mode = e && *e ? atoi(e) : 1;
    if (s_mode && (s_mask & WWS_IRQ)) g_spu_native_irq = native_irq;
    return s_mode;
}
/* One in 61 calls of each kind, 400 of each: which, the first registers, the tags, the manager's memory */
static void record(spu_context* c, int what)
{
    static volatile long calls[16], kept[16]; static volatile long busy;
    const int k = __builtin_ctz((unsigned)what);
    if (__atomic_fetch_add(&calls[k], 1, __ATOMIC_RELAXED) % 61 || kept[k] >= 400) return;
    while (__atomic_exchange_n(&busy, 1, __ATOMIC_ACQUIRE)) {}
    if (kept[k]++ < 400) {
        const uint32_t h[8] = { 0x53575731u, (uint32_t)what, spu_mfc_tags_done(c), c->list_stall_stat, c->event_status, c->event_mask, 0, 0 };
        fwrite(h, sizeof h, 1, s_rec); fwrite(c->gpr, 16, 8, s_rec); fwrite(c->ls, 1, 0x4000, s_rec); fflush(s_rec);
    }
    __atomic_store_n(&busy, 0, __ATOMIC_RELEASE);
}
static inline int on(spu_context* c, int what)
{
    int m = s_mode; if (__builtin_expect(m < 0, 0)) m = mode_init();
    if (__builtin_expect(s_rec != NULL, 0)) record(c, what);
    return (m == 1 || (m == 3 && g_ps3_ab != 0)) && (s_mask & what) && !g_ps3_chainrec && !g_ps3_mfc_trace;
}
static inline int pending(const spu_context* c) { return (c->event_status & c->event_mask) != 0; }

int gt5p_wws_poll(spu_context* c, int fused)            /* 0x22C0, back through r4 */
{
    (void)fused; if (!on(c, WWS_POLL)) return 0;
    c->gpr[3] = splat(tags_done(c, c->gpr[3]._u32[0]) ? ~0u : 0u);
    return 1;
}
int gt5p_wws_poll_open(spu_context* c, int fused)       /* 0x22B0: the same, and interrupts may come first */
{
    if (pending(c)) return 0;
    return gt5p_wws_poll(c, fused);
}
int gt5p_wws_load(spu_context* c, int fused)            /* 0x1B08 */
{
    (void)fused; if (!on(c, WWS_LOAD)) return 0;
    c->gpr[3] = splat((uint32_t)load_program(c, c->gpr[3]._u32[0], c->gpr[4]._u32[0], c->gpr[5]._u32[0]));
    return 1;
}
int gt5p_wws_save(spu_context* c, int fused)            /* 0x2AB0, back through r4 */
{
    (void)fused; if (!on(c, WWS_SAVE)) return 0;
    c->gpr[3] = splat((uint32_t)save_last(c));
    return 1;
}
int gt5p_wws_done(spu_context* c, int fused)            /* 0x3350 */
{
    (void)fused; if (!on(c, WWS_DONE)) return 0;
    const u128 r0 = c->gpr[0];
    const int r = job_done(c);
    c->gpr[0] = r0; c->gpr[3] = splat((uint32_t)r);
    return 1;
}
/* Before the runtime takes an interrupt: done on the spot, the interrupted code just goes on */
static int native_irq(spu_context* c)
{
    if (!on(c, WWS_IRQ)) return 0;
    const u128 r0 = c->gpr[0];
    c->srr0 = c->pc; c->int_enable = 0;
    interrupt(c);
    c->gpr[0] = r0; c->int_enable = 1;
    return 1;
}
/* 0xA2C: nothing here touches the interrupted code's registers, so nothing is saved */
int gt5p_wws_irq(spu_context* c, int fused)
{
    (void)fused; if (!on(c, WWS_IRQ)) return 0;
    const u128 r0 = c->gpr[0];
    interrupt(c);
    c->gpr[0] = r0;
    c->int_enable = 1; c->pc = c->srr0;
    return -1;
}
int gt5p_wws_return(spu_context* c, int fused)          /* 0x3298, on at 0x2C10 */
{
    (void)fused; if (!on(c, WWS_RETURN)) return 0;
    gt5p_car_gate_body_end(c);
    job_returned(c);
    return 1;
}
int gt5p_wws_claim(spu_context* c, int fused)           /* 0x3020 */
{
    (void)fused; if (!on(c, WWS_CLAIM)) return 0;
    const u128 r0 = c->gpr[0];
    claim(c);
    c->gpr[0] = r0; c->gpr[3] = splat(0);
    return 1;
}
int gt5p_wws_launch(spu_context* c, int fused)          /* 0x31B0 */
{
    (void)fused; if (traced(c) || !on(c, WWS_LAUNCH)) return 0;
    const u128 r0 = c->gpr[0];
    launch(c);
    c->gpr[0] = r0;
    return 1;
}
int gt5p_wws_main(spu_context* c, int fused)            /* 0x2C10, on at 0x2CF0 */
{
    (void)fused; if (traced(c) || !on(c, WWS_MAIN)) return 0;
    main_loop(c);
    return 1;
}
