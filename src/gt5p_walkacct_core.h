/* Exclusive time accounting for the FIFO walk (src/gt5p_walkacct.cpp; private diagnostic builds only).
 *
 * One owner thread (the walker). The walk is partitioned into nonoverlapping categories: at every switch the ticks
 * since the previous switch go to the category that was current, so the categories of one walk sum exactly to the
 * walk's own interval (begin .. end). Nested wrappers switch to their category and back to the caller's on return.
 * Counters are written only by the owner; another thread reads them racily (each 64-bit value atomic). No
 * allocation, no lock, no OS call: one TSC read per switch. */
#pragma once
#include <stdint.h>

enum {
    WA_OUTSIDE = 0,   /* not inside a walk (never accumulated) */
    WA_RESIDUAL,      /* the walk minus the wrapped backend calls: FIFO parsing, method handlers, direct calls */
    WA_DRAW_IX, WA_DRAW_ARR, WA_DRAW_IMM, WA_CLEAR, WA_STATE, WA_TEX, WA_FRAME,
    /* Command-layer scopes, set only by a private compile of cellGcmSys.c (GT5P_WALKACCT_RT; see
     * scripts/diag/walkacct_rt_patch.py). Switch-only: each packet's handling is charged to its class (first method,
     * or WA_M_REPORT) until the next header of the walk's main loop switches back to WA_RESIDUAL (then: header decode,
     * jumps/calls/returns, parks, unknown words, the preamble). Inside the fast path's multi-header burst there is no
     * switch back: a burst header's decode is charged to the previous packet's class, and the clock is read only when
     * the class changes. Backend calls made inside a packet still nest into their own categories above. */
    WA_LOCK,          /* acquiring the FIFO walk's SRW lock */
    WA_FLIP,          /* a flip word (0xFEADxxxx): flip request and the catch-up decision */
    WA_TAIL,          /* after the walk loop: watchdogs, get/ref publication, lock release */
    WA_M_XCONST,      /* transform constants 0x1EFC, 0x1F00-0x1F7F */
    WA_M_XPROG,       /* transform program 0x0B80-0x0BFF, load/start 0x1E9C/0x1EA0 */
    WA_M_DRAW,        /* begin/end, draw arrays, index array, draw index 0x1808-0x1827 */
    WA_M_VTXARR,      /* vertex array offset/format 0x1680-0x16BF, 0x1740-0x177F */
    WA_M_VTXIMM,      /* immediate vertex data 0x1500-0x15FF, 0x1880-0x19FF, 0x1C00-0x1CFF, 0x1E40-0x1E7F */
    WA_M_TEX,         /* textures 0x1A00-0x1BFF, vertex textures 0x0900-0x09FF */
    WA_M_FRAG,        /* shader program 0x08E4, shader control 0x1D60 */
    WA_M_SURF,        /* context DMAs and surfaces 0x0180-0x02FF */
    WA_M_SYNC,        /* semaphores 0x64-0x6C, reference 0x50, back-end semaphores 0x1D6C/0x1D70 */
    WA_M_REPORT,      /* a packet that writes NV4097_GET_REPORT (0x1800): the general (slow) body */
    WA_M_SUBCH,       /* subchannels 1-7: copies, blits, user commands */
    WA_M_STATE,       /* every other subchannel-0 method */
    WA_N
};

typedef struct WaAcct WaAcct;
struct WaAcct {
    uint64_t ticks[WA_N];      /* exclusive ticks per category */
    uint64_t calls[WA_N];      /* entries per category (WA_RESIDUAL: header decodes in the main loop) */
    uint64_t walks;
    uint64_t refused;          /* command-layer switches refused (inside a wrapped call, or outside a walk) */
    uint64_t walk_ticks;       /* sum of whole-walk intervals (begin .. end) */
    uint64_t other_thread;     /* wrapped calls made on a thread other than the owner, or outside a walk */
    uint64_t t_last, walk_t0;
    int cur;
    int depth;                 /* nesting depth inside the walk (0 = only the walk itself) */
};

static inline void wa_switch(WaAcct* a, int to, uint64_t now)
{
    a->ticks[a->cur] += now - a->t_last;
    a->t_last = now;
    a->cur = to;
}
static inline void wa_walk_begin(WaAcct* a, uint64_t now)
{
    a->t_last = now; a->cur = WA_RESIDUAL; a->depth = 0; a->walks++;
    a->walk_t0 = now;
}
static inline void wa_walk_end(WaAcct* a, uint64_t now)
{
    wa_switch(a, WA_OUTSIDE, now);
    a->ticks[WA_OUTSIDE] = 0;       /* outside time is not accounted */
    a->walk_ticks += now - a->walk_t0;
}
/* Enter a wrapped call: returns the category to restore on exit. */
static inline int wa_enter(WaAcct* a, int cat, uint64_t now)
{
    const int prev = a->cur;
    wa_switch(a, cat, now);
    a->calls[cat]++; a->depth++;
    return prev;
}
static inline void wa_leave(WaAcct* a, int prev, uint64_t now)
{
    wa_switch(a, prev, now);
    a->depth--;
}
/* Command-layer switch (no stack): only at nesting depth 0 inside a walk; otherwise refused and counted.
 * wa_scope_check: -1 refuse, 0 same category (no clock read needed), 1 switch. */
static inline int wa_scope_check(const WaAcct* a, int cat)
{
    if (a->cur == WA_OUTSIDE || a->depth != 0) return -1;
    return cat != a->cur;
}
static inline void wa_scope_apply(WaAcct* a, int cat, int sw, uint64_t now)
{
    if (sw) wa_switch(a, cat, now);
    a->calls[cat]++;
}
static inline int wa_scope(WaAcct* a, int cat, uint64_t now)
{
    const int c = wa_scope_check(a, cat);
    if (c < 0) { a->refused++; return 0; }
    wa_scope_apply(a, cat, c, now);
    return 1;
}
/* Packet class from the first method of a header (subchannel, method offset). */
static inline int wa_method_class(uint32_t subch, uint32_t m)
{
    if (subch != 0) return WA_M_SUBCH;
    if (m == 0x1EFCu || (m >= 0x1F00u && m < 0x1F80u)) return WA_M_XCONST;
    if ((m >= 0x0B80u && m < 0x0C00u) || m == 0x1E9Cu || m == 0x1EA0u) return WA_M_XPROG;
    if (m >= 0x1808u && m < 0x1828u) return WA_M_DRAW;
    if ((m >= 0x1680u && m < 0x16C0u) || (m >= 0x1740u && m < 0x1780u)) return WA_M_VTXARR;
    if ((m >= 0x1500u && m < 0x1600u) || (m >= 0x1880u && m < 0x1A00u) || (m >= 0x1C00u && m < 0x1D00u) ||
        (m >= 0x1E40u && m < 0x1E80u)) return WA_M_VTXIMM;
    if ((m >= 0x1A00u && m < 0x1C00u) || (m >= 0x0900u && m < 0x0A00u)) return WA_M_TEX;
    if (m == 0x08E4u || m == 0x1D60u) return WA_M_FRAG;
    if (m >= 0x0180u && m < 0x0300u) return WA_M_SURF;
    if (m == 0x1800u) return WA_M_REPORT;
    if (m == 0x0050u || (m >= 0x0064u && m <= 0x006Cu) || m == 0x1D6Cu || m == 0x1D70u) return WA_M_SYNC;
    return WA_M_STATE;
}
/* Class of a whole packet (header type 0 incrementing / 2 non-incrementing): a data-less header (NOP) stays
 * WA_RESIDUAL; a subchannel-0 packet whose methods include 0x1800 is a report packet (the walk sends it through the
 * general body); otherwise the first method's class. */
static inline int wa_packet_class(uint32_t type, uint32_t subch, uint32_t method, uint32_t count)
{
    if (!count) return WA_RESIDUAL;
    if (subch == 0 && (type == 0 ? (method <= 0x1800u && 0x1800u < method + count * 4u) : method == 0x1800u))
        return WA_M_REPORT;
    return wa_method_class(subch, method);
}
/* Class of a raw (host-order) FIFO word that a burst iteration is about to decode: a method header's packet class;
 * anything else (jump, call, return, flip word, unfilled block, other type) is WA_RESIDUAL. */
static inline int wa_header_class(uint32_t w)
{
    const uint32_t type = w >> 29;
    if ((w & 3u) != 0u || w == 0x00020000u || (w & 0xFFFF0000u) == 0xFEAD0000u || w == 0xFFFFFFFFu ||
        (type != 0u && type != 2u))
        return WA_RESIDUAL;
    return wa_packet_class(type, (w >> 13) & 7u, w & 0x1FFCu, (w >> 18) & 0x7FFu);
}
