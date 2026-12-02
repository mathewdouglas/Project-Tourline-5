/* Job-list wait recorder (diagnostic, default off, private builds only): the decision core, free of Windows
 * and of the runtime so that scripts/test/jobwait.py can drive it on synthetic guest memory.
 * See src/gt5p_jobwait.cpp for the switch, the hooks and the dump.
 *
 * What the guest does (01.04 disassembly, scripts/cdis.py 0x00C3503C, 0x00D1AB10):
 *   wait(obj) at 0x00C3503C; obj = r3 -> r31:
 *     obj+0x10 u32 target, obj+0x14 u32 generation, obj+0x18 s64 status (negative = done), obj+0x2C u32 queue.
 *     queue = *(obj+0x2C) -> r30: queue+0x80 u32 header EA, queue+0xDC u32 current generation,
 *     queue+0xE0 u16 ring base; bit 33 of the u64 at queue+0xE0 selects a lock taken around the loop.
 *   loop at 0x00C350C0 (lifted as func_00C350C0, spin-patched: gt5p_spin_pause on each failed pass):
 *     status < 0                       -> done
 *     d = gen(obj) - gen(queue); (u32)(d + 2) > 2 -> done (generation left the 3-deep window)
 *     q = (d + 3 + ring) mod 3 (signed);  done when 0x00D1AB10(queue+0x80, q, target):
 *       row = header + 0x40 + 16*q;  min(be16 row+2, row+4, ... row+0xE) >= target (unsigned).
 *   On done the loop sets the status sign bit and returns.
 * The row is the WWS job list's per-queue row (docs/progress-gt5.md): +0 and +2 the queue cursors, +4..+0xE one
 * halfword per SPU, the lowest job index that SPU has in flight (0xFFFF none). The SPU policy module (wwsjob)
 * changes them with PUTLLC on the header line; every such commit reaches spu_coh_notify_write*, whose line
 * watch (spu_coh_watch_line) calls jw_on_line under the lock-line lock. A plain PPU store to the line while no
 * SPU holds a reservation on it does not reach the watch: the analyzer reports a row change it cannot attribute.
 */
#pragma once
#include <stdint.h>
#include <string.h>

#define JW_LINES    16      /* watched header lines */
#define JW_THREADS  48      /* waiter thread slots */
#define JW_EPIS     2048    /* episodes per waiter thread */
#define JW_SITES    8       /* distinct spin call sites counted per thread */

static inline uint16_t jw_be16(const uint8_t* p) { return (uint16_t)((p[0] << 8) | p[1]); }
static inline uint32_t jw_be32(const uint8_t* p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }
static inline uint64_t jw_be64(const uint8_t* p) { return ((uint64_t)jw_be32(p) << 32) | jw_be32(p + 4); }

/* One committed write to a watched header line: bytes +0x30..+0x7F after the write (queue list pointers and
 * the four rows). */
struct JwRowEv {
    uint64_t tsc;
    uint32_t line;
    uint32_t tid;        /* host thread that committed it */
    int8_t   src_wid;    /* SPURS workload that thread was running (-1 none) */
    uint8_t  li, pad0, pad1;
    uint32_t seq;        /* order of commits (the lock-line lock serializes them) */
    uint8_t  b[80];
};

/* A per-SPU in-flight marker that changed to a job index: the job's 8-byte list entry and the 8 bytes at its
 * descriptor + 0x10 (code EA), read only from committed pages. flags: 1 entry read, 2 descriptor read. */
struct JwJobEv {
    uint64_t tsc;
    uint32_t line, seq;
    uint8_t  q, spu, flags, pad;
    uint16_t idx, pad2;
    uint32_t list_ea;
    uint64_t entry;
    uint64_t code;
};

struct JwLine { uint32_t ea; int init; uint8_t prev[80]; };

struct JwLines {
    JwLine   l[JW_LINES];
    int      n;
    JwRowEv* rows; uint32_t rows_cap, rows_n, rows_drop;
    JwJobEv* jobs; uint32_t jobs_cap, jobs_n, jobs_drop;
    uint32_t seq, deref_skip, unknown_line;
};

/* Under the lock-line lock (production) or single-threaded (tests). mem = guest base; ok(ea, len) says whether
 * [ea, ea+len) may be read without touching an uncommitted page. Never writes guest memory. */
template <typename OkFn>
static inline void jw_on_line(JwLines* L, uint32_t line, const uint8_t* mem, uint64_t tsc, uint32_t tid,
                              int src_wid, OkFn ok)
{
    int li = -1;
    for (int i = 0; i < L->n; i++) if (L->l[i].ea == line) { li = i; break; }
    if (li < 0) { L->unknown_line++; return; }
    JwLine& sh = L->l[li];
    const uint8_t* cur = mem + line + 0x30;
    const uint32_t seq = ++L->seq;
    if (L->rows_n < L->rows_cap) {
        JwRowEv& e = L->rows[L->rows_n++];
        e.tsc = tsc; e.line = line; e.tid = tid; e.src_wid = (int8_t)src_wid; e.li = (uint8_t)li;
        e.pad0 = e.pad1 = 0; e.seq = seq;
        memcpy(e.b, cur, 80);
    } else L->rows_drop++;
    uint8_t now[80];
    memcpy(now, cur, 80);
    if (sh.init) {
        for (uint32_t q = 0; q < 4; q++) {
            const uint32_t list_ea = jw_be32(now + 4 * q);
            for (uint32_t s = 0; s < 6; s++) {
                const uint32_t o = 0x10 + 16 * q + 4 + 2 * s;
                const uint16_t v = jw_be16(now + o);
                if (v == jw_be16(sh.prev + o) || v == 0xFFFFu) continue;
                if (L->jobs_n >= L->jobs_cap) { L->jobs_drop++; continue; }
                JwJobEv& j = L->jobs[L->jobs_n++];
                memset(&j, 0, sizeof j);
                j.tsc = tsc; j.line = line; j.seq = seq; j.q = (uint8_t)q; j.spu = (uint8_t)s; j.idx = v;
                j.list_ea = list_ea;
                const uint64_t ea = (uint64_t)list_ea + 8ull * v;
                if (list_ea >= 0x10000u && ea + 8 <= 0xE0000000ull && ok((uint32_t)ea, 8u)) {
                    j.entry = jw_be64(mem + ea); j.flags |= 1;
                    const uint32_t desc = (uint32_t)j.entry;
                    if (desc >= 0x10000u && (desc & 0xF) == 0 && (uint64_t)desc + 0x18 <= 0xE0000000ull &&
                        ok(desc + 0x10, 8u)) { j.code = jw_be64(mem + desc + 0x10); j.flags |= 2; }
                    else L->deref_skip++;
                } else L->deref_skip++;
            }
        }
    }
    memcpy(sh.prev, now, 80);
    sh.init = 1;
}

/* ---- waiter side ---- */
enum { JW_OPEN = 0, JW_ROW = 1, JW_STATUS = 2, JW_GEN = 3, JW_SUPERSEDED = 4, JW_CENSORED = 5 };

struct JwEpi {
    uint64_t t_first, t_last_pre, t_last_post, t_end, sleep_tsc;
    uint32_t obj, queue, hd, target, gen_obj, gen_q, ring, q;
    uint32_t caller[3];
    uint32_t n_calls, n_pause, n_yield, n_sleep;
    uint16_t row_first[8], row_end[8];
    uint8_t  end;        /* JW_* */
    uint8_t  left;       /* first call seen had a nonzero counter: the wait began before arming */
    uint8_t  bad;        /* bit 0: identity changed inside one invocation; bit 1: queue not *(obj+0x2C);
                            bit 2: generation outside the window at the first call */
    uint8_t  pad;
};

struct JwSite { uint64_t begin; uint64_t calls; };

struct JwThread {
    volatile long busy;      /* inside a hook */
    uint32_t tid;
    uint32_t n, over;        /* episodes, episodes dropped (table full) */
    uint32_t cont_after_done;/* a call continued an invocation the evaluator had called done */
    uint32_t other_calls;    /* spin calls from other sites */
    int      open;           /* index of the open episode, -1 none */
    int      closed_done;    /* the last episode ended with JW_ROW/STATUS/GEN and no new invocation yet */
    JwSite   site[JW_SITES]; uint32_t site_over;
    JwEpi    e[JW_EPIS];
};

/* The guest's own predicate at 0x00C350C0, evaluated on the bytes it reads. Returns JW_ROW/STATUS/GEN when the
 * loop would exit, JW_OPEN when it would spin; fills q/hd/row (8 halfwords: +0..+0xE) when it reaches the row. */
static inline int jw_eval(const uint8_t* mem, uint32_t obj, uint32_t queue, uint32_t* q_out, uint32_t* hd_out,
                          uint16_t row_out[8])
{
    if ((int64_t)jw_be64(mem + obj + 0x18) < 0) return JW_STATUS;
    const uint32_t d = jw_be32(mem + obj + 0x14) - jw_be32(mem + queue + 0xDC);
    if ((uint32_t)(d + 2u) > 2u) return JW_GEN;
    const int32_t x = (int32_t)(d + 3u) + (int32_t)jw_be16(mem + queue + 0xE0);
    const int32_t q = x - 3 * (x / 3);   /* the guest's mulhw-by-0x55555556 signed remainder */
    const uint32_t hd = jw_be32(mem + queue + 0x80);
    const uint8_t* row = mem + hd + 0x40 + 16u * (uint32_t)q;
    uint32_t m = 0xFFFFFFFFu;
    for (int k = 0; k < 8; k++) {
        const uint16_t v = jw_be16(row + 2 * k);
        row_out[k] = v;
        if (k && v < m) m = v;
    }
    *q_out = (uint32_t)q; *hd_out = hd;
    return m >= jw_be32(mem + obj + 0x10) ? JW_ROW : JW_OPEN;
}

/* Spin phase of call i (gt5p_spin_pause with yielding on): 0 pause, 1 yield, 2 timer sleep. */
static inline int jw_phase(uint32_t i, int yield) { return (!yield || i < 32) ? 0 : i < 64 ? 1 : 2; }

/* A spin call from the target site. regs: r1, r30, r31 of the waiting guest thread. Returns the episode index
 * or -1 (table full). */
static inline int jw_pre(JwThread* t, const uint8_t* mem, uint64_t r1, uint64_t r30, uint64_t r31, uint32_t i,
                         int yield, uint64_t tsc)
{
    const uint32_t obj = (uint32_t)r31, queue = (uint32_t)r30;
    if (i == 0 || t->open < 0) {
        if (t->open >= 0) { JwEpi& o = t->e[t->open]; o.end = JW_SUPERSEDED; o.t_end = o.t_last_post; t->open = -1; }
        if (i != 0 && t->closed_done) t->cont_after_done++;
        t->closed_done = 0;
        if (t->n >= JW_EPIS) { t->over++; return -1; }
        const int k = (int)t->n++;
        JwEpi& e = t->e[k];
        memset(&e, 0, sizeof e);
        e.t_first = tsc; e.obj = obj; e.queue = queue; e.left = i != 0;
        e.target = jw_be32(mem + obj + 0x10); e.gen_obj = jw_be32(mem + obj + 0x14);
        e.gen_q = jw_be32(mem + queue + 0xDC); e.ring = jw_be16(mem + queue + 0xE0);
        if (jw_be32(mem + obj + 0x2C) != queue) e.bad |= 2;
        uint32_t q = 0, hd = 0;
        const int r = jw_eval(mem, obj, queue, &q, &hd, e.row_first);
        if (r == JW_GEN || r == JW_STATUS) e.bad |= 4;
        e.q = q; e.hd = hd;
        /* Guest frames: 0x00C3503C's own frame is r1 (LR saved at r1+0xA0); back chain for two more. */
        e.caller[0] = (uint32_t)jw_be64(mem + (uint32_t)r1 + 0xA0);
        {   /* caller frame = r1 + 0x90 (0x00C3503C's frame size); its LR save word is at its back chain + 16 */
            const uint32_t f1 = (uint32_t)r1 + 0x90u;
            const uint32_t f2 = (uint32_t)jw_be64(mem + f1);
            if (f2 >= 0x10000u && f2 < 0xE0000000u) {
                e.caller[1] = (uint32_t)jw_be64(mem + f2 + 16);
                const uint32_t f3 = (uint32_t)jw_be64(mem + f2);
                if (f3 >= 0x10000u && f3 < 0xE0000000u) e.caller[2] = (uint32_t)jw_be64(mem + f3 + 16);
            }
        }
        t->open = k;
    }
    JwEpi& e = t->e[t->open];
    if (e.obj != obj || e.queue != queue) e.bad |= 1;
    e.n_calls++;
    const int ph = jw_phase(i, yield);
    if (ph == 0) e.n_pause++; else if (ph == 1) e.n_yield++; else e.n_sleep++;
    e.t_last_pre = tsc;
    return t->open;
}

/* After the spin call returned: the guest re-tests at once; if the predicate holds now, close the episode. */
static inline void jw_post(JwThread* t, const uint8_t* mem, int k, uint32_t i, int yield, uint64_t tsc)
{
    if (k < 0 || t->open != k) return;
    JwEpi& e = t->e[k];
    if (jw_phase(i, yield) == 2) e.sleep_tsc += tsc - e.t_last_pre;
    e.t_last_post = tsc;
    uint32_t q = 0, hd = 0; uint16_t row[8];
    const int r = jw_eval(mem, e.obj, e.queue, &q, &hd, row);
    if (r == JW_OPEN) return;
    e.end = (uint8_t)r; e.t_end = tsc;
    if (r == JW_ROW) memcpy(e.row_end, row, sizeof row);
    t->open = -1; t->closed_done = 1;
}

static inline void jw_site_count(JwThread* t, uint64_t begin)
{
    for (int i = 0; i < JW_SITES; i++) {
        if (t->site[i].begin == begin) { t->site[i].calls++; return; }
        if (!t->site[i].begin) { t->site[i].begin = begin; t->site[i].calls = 1; return; }
    }
    t->site_over++;
}

/* At disarm: an open episode is right-censored. */
static inline void jw_censor(JwThread* t)
{
    if (t->open >= 0) { JwEpi& o = t->e[t->open]; o.end = JW_CENSORED; o.t_end = o.t_last_post; t->open = -1; }
}
