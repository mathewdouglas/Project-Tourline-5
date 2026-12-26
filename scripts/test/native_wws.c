/* Harness of scripts/test/native_wws.py: the lifted WWS job manager against src/gt5p_native_wws.c.
 * Both get the same local store and registers, the same answers from the transfer engine (a stream of random
 * "done" bits, lines of memory that depend on their address, stores that fail now and then), and must send the
 * same commands and leave the same local store. */
#define SPU_WRCH_NO_MACRO
#include "spu_context.h"
#include "spu_helpers.h"
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gt5p_native_wws.c"

typedef void (*spu_fn)(spu_context*);
volatile int g_spu_fast = 1, g_spu_chain_back = 1, g_yz_lockstep_on = 0, g_spu_tlc_fast = 1, g_spu_task_any = 0, g_gt5p_pm_chain = 0, g_ps3_ab = -1;
volatile int g_spu_exp = 1;
int g_spu_drain_ret_fast = 0, g_spu_ib_direct = 0; unsigned g_spu_stack_reset_n = 0; void* volatile g_pm_flow_ctx = 0;
ps3_chainrec_fn volatile g_ps3_chainrec; ps3_mfc_trace_fn volatile g_ps3_mfc_trace;
__declspec(thread) uint32_t g_spu_recent_n, g_spu_recent[256]; __declspec(thread) spu_fn g_spu_trampoline_fn; __declspec(thread) unsigned long long g_spu_hops;
int (*g_spu_native_irq)(spu_context*); __declspec(thread) void* g_sn_defer_ctx; __declspec(thread) unsigned g_sn_defer;
int gt5p_pm_chain_slow(int m) { (void)m; return 0; }
int spu_ib_direct_init(void) { return 0; }
void spu_task_launch_check(spu_context* c, void* f) { (void)c; (void)f; }
void spu_depth_guard(spu_context* c) { (void)c; }
void yz_lockstep_tick(spu_context* c) { (void)c; }
void spu_img_restore_slow(spu_context* c, int32_t id) { c->image_id = id; }
#define NOHOOK(n) void n(spu_context* c) { (void)c; }
#define NOJUMP(n) int n(spu_context* c, int f) { (void)c; (void)f; return 0; }
NOHOOK(gt5p_chain_slot_claim) NOHOOK(gt5p_chain_body_start) NOHOOK(gt5p_chain_body_end) NOHOOK(gt5p_chain_job_done) NOHOOK(gt5p_chain_dep_dec)
NOHOOK(gt5p_chain_dep_exit) NOHOOK(gt5p_chain_ready_store)

static spu_fn s_fn[65536];
void spu_register_function(uint32_t a, spu_fn f) { s_fn[(a & 0x3FFFF) >> 2] = f; }
void spu_register_image(int i, const char* n) { (void)i; (void)n; }
void spu_register_image_source(int i, uint32_t e, uint32_t s) { (void)i; (void)e; (void)s; }
void spu_set_image_id(int i) { (void)i; }

static uint64_t mix(uint64_t x) { x ^= x >> 30; x *= 0xBF58476D1CE4E5B9ull; x ^= x >> 27; x *= 0x94D049BB133111EBull; return x ^ x >> 31; }
static uint64_t s_seed; static uint32_t s_polls, s_atoms, s_steps; static int s_masked, s_ready; static jmp_buf s_out;
/* ---- what was asked for ---- */
#define LOGN 4096
typedef struct { uint32_t what, a, b, c, d; uint64_t sum; } rec;
static rec s_log[LOGN]; static uint32_t s_n;
static void note(uint32_t what, uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint64_t sum) { if (s_n < LOGN) { const rec r = { what, a, b, c, d, sum }; s_log[s_n] = r; } if (++s_n > LOGN) longjmp(s_out, 2); }
static uint64_t sum_of(const uint8_t* p, uint32_t n) { uint64_t h = n; for (uint32_t i = 0; i < n; i++) h = (h ^ p[i]) * 0x100000001B3ull; return h; }
static struct { uint32_t ea; uint8_t b[128]; } s_line[64]; static int s_lines;
static uint32_t s_hd, s_q, s_list;               /* a job list: header, which of its lists, where that is */
static void be(uint8_t* p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
/* An entry of a list: the end, a job, a counter, a step, or on to another list */
static uint64_t entry_at(uint32_t ea)
{
    const uint64_t r = mix(s_seed ^ 0x1234567 ^ ea); const uint32_t k = (uint32_t)(r % 16);
    const uint32_t type = k < 3 ? 0 : k < 10 ? 1 : k < 12 ? 2 : k < 14 ? 3 : k < 15 ? 4 : 5;
    const uint32_t w1 = type == 1 ? 0x40100000u + (uint32_t)(r >> 40) % 64 * 128 : type == 4 ? (uint32_t)(r >> 40) % 4 : 0x01A00000u + (uint32_t)(r >> 40) % 64 * 2;
    return (uint64_t)((uint32_t)(r >> 32) % 32 << 20 | type) << 32 | w1;
}
static uint8_t* line(uint32_t ea)
{
    for (int i = 0; i < s_lines; i++) if (s_line[i].ea == ea) return s_line[i].b;
    if (s_lines == 64) longjmp(s_out, 3);
    s_line[s_lines].ea = ea;
    for (int i = 0; i < 64; i++) { const uint64_t r = mix(s_seed ^ ea ^ (uint64_t)i << 40); s_line[s_lines].b[2 * i] = (r & 7) ? 0 : (uint8_t)(r >> 8); s_line[s_lines].b[2 * i + 1] = (uint8_t)(r >> 16) % 5; }
    if (ea == s_hd && s_hd) {
        uint8_t* b = s_line[s_lines].b; be(b + 8, s_q); be(b + 12, 5);
        for (uint32_t k = 0; k < 4; k++) { be(b + 0x30 + k * 4, s_list + k * 0x1000); const uint64_t r = mix(s_seed ^ 0x4444 ^ k); b[0x40 + k * 16] = 0; b[0x41 + k * 16] = (uint8_t)(r % 40); b[0x42 + k * 16] = 0; b[0x43 + k * 16] = (uint8_t)((r >> 8) % 40);
            for (int i = 4; i < 16; i += 2) { const uint32_t v = (r >> (12 + i)) & 1 ? 0xFFFF : (uint32_t)(r >> (16 + i)) % 40; b[0x40 + k * 16 + i] = (uint8_t)(v >> 8); b[0x41 + k * 16 + i] = (uint8_t)v; } }
    }
    return s_line[s_lines++].b;
}
/* ---- whole queues: a memory, transfers that take their time, groups that wait at a stop ---- */
#define Q_IN 0x40000000u
#define Q_OUT 0x40040000u
#define Q_CODE 0x40200000u
#define Q_PROG 0x40100000u
#define Q_CNT 0x01A00000u
#define Q_KB8 8192u
static uint8_t q_mem[0x80000]; static uint32_t q_n; static uint64_t q_t;      /* q_t: the timing, not the work */
static struct { uint8_t cmd, tag; uint32_t lsa, ea, n; } q_x[256]; static int q_xn;
static int s_engine, s_step; static uint32_t s_pend; static spu_context* q_c;
static uint32_t qr(uint32_t n) { q_t = q_t * 6364136223846793005ull + 1442695040888963407ull; return (uint32_t)(mix(q_t) % n); }
static uint32_t qh(uint32_t p, uint32_t what, uint32_t n) { return (uint32_t)(mix(s_seed ^ (uint64_t)p << 32 ^ what * 0x9E3779B1u) % n); }
/* The list: jobs, now and then a step, and waits for the counter of the eight entries before */
static uint32_t q_type(uint32_t p) { return p >= q_n ? 0 : p % 8 == 7 && qh(p, 1, 2) ? 2 : qh(p, 2, 12) == 0 ? 3 : 1; }
static uint64_t q_entry(uint32_t p) { const uint32_t t = q_type(p); return (uint64_t)(t == 1 ? 256u << 16 | 1 : t) << 32 | (t == 1 ? Q_PROG + p * 256 : t == 2 ? Q_CNT + p / 8 * 16 : 0); }
static int q_counts(uint32_t p) { return qh(p, 3, 3) != 0; }
/* A job's load program: 3 buffers, its code, what it reads (often what the job before writes) and writes */
static uint32_t q_prog(uint32_t p, uint32_t (*w)[2])
{
    uint32_t n = 0, part = 0; const uint32_t lay = qh(p / (1 + qh(0, 4, 4)), 5, 4), num = 4 + (lay & 1) + (lay == 2);
    #define W(a, b) (w[n][0] = (a), w[n][1] = (b), n++)
    W(1u << 9 | 0 << 5, (16u + (lay == 3) * 2) << 24 | 8u << 16 | 2u << 8);
    W(1u << 9 | 1u << 5, (40u + lay * 4) << 24 | 8u << 16 | num << 8);
    W(1u << 9 | 2u << 5, (112u - (lay == 3) * 8) << 24 | 8u << 16 | 4u << 8);
    W(512u << 18 | 0x8000u | (qh(p, 32, 4) != 0) << 13 | 2u << 9, Q_CODE + qh(p, 6, 3) * Q_KB8);      /* mostly kept for the next */
    #define SIZE(k) ((8 + qh(p, 20 + (k), 56)) * 8)
    for (uint32_t i = 0, k = 1 + qh(p, 7, 2); i < k; i++, part++) {
        uint32_t ea = Q_IN + qh(p, 8 + i, 6) * Q_KB8, b = 1u + (qh(p, 13 + i, 4) == 0), size = SIZE(i), keep = qh(p, 34 + i, 2);
        if (p && q_type(p - 1) == 1 && qh(p, 10 + i, 3)) {      /* what the job before writes, through the other buffer: in the same one it would be taken over and never written */
            const uint32_t o = i ^ qh(p, 12, 2); ea = Q_OUT + (p - 1) % 16 * 2 * Q_KB8 + o * Q_KB8; b = qh(p - 1, 17 + o, 4) == 0 ? 1 : 2; keep = 0;
        }
        W(size << 18 | 0x8000u | keep << 13 | 2u << 9 | b << 5 | part, ea);
    }
    for (uint32_t i = 0; i < 2; i++, part++)
        W(SIZE(4 + i) << 18 | (qh(p, 15 + i, 5) == 0) << 15 | 3u << 12 | 2u << 9 | (1u + (qh(p, 17 + i, 4) == 0)) << 5 | part, Q_OUT + p % 16 * 2 * Q_KB8 + i * Q_KB8);
    if (q_counts(p)) W(4u << 9, Q_CNT + p / 8 * 16);
    if (qh(p, 19, 4)) W(3u << 9, qh(p, 30, 5) ? 7 : 1 + qh(p, 31, 7));
    W(5u << 9, 0);
    return n;
}
static uint8_t q_byte(uint32_t ea) { if (ea >= Q_IN && ea < Q_IN + sizeof q_mem) return q_mem[ea - Q_IN]; const uint32_t o = ea % Q_KB8; return o >= 16 && o < 20 ? o == 18 : (uint8_t)mix(ea); }
static void q_do(int i)
{
    if (s_step) printf("    done %02X tag %u %05X %08X %X\n", q_x[i].cmd, q_x[i].tag, q_x[i].lsa, q_x[i].ea, q_x[i].n);
    uint8_t* l = q_c->ls + q_x[i].lsa; const uint32_t ea = q_x[i].ea, n = q_x[i].n;
    if (q_x[i].cmd == 0x20) { }
    else if (q_x[i].lsa == 0xC00) { uint32_t w[24][2]; const uint32_t k = q_prog((ea - Q_PROG) / 256, w); memset(l, 0, n); for (uint32_t j = 0; j < k; j++) { wr32(l + j * 8, w[j][0]); wr32(l + j * 8 + 4, w[j][1]); } }
    else if (q_x[i].lsa == 0xD00) for (uint32_t j = 0; j < n; j += 8) { const uint64_t e = q_entry((ea - s_list) / 8 + j / 8); wr32(l + j, (uint32_t)(e >> 32)); wr32(l + j + 4, (uint32_t)e); }
    else if (q_x[i].lsa == 0x14C0) memcpy(l, line(ea & ~127u) + (ea & 127), n);
    else for (uint32_t j = 0; j < n; j++) l[j] = q_byte(ea + j);
    q_x[i] = q_x[--q_xn];
}
static void q_finish(uint32_t mask) { for (int i = 0; i < q_xn;) if (mask >> q_x[i].tag & 1) q_do(i); else i++; }
static uint32_t q_poll(void)
{
    if (++s_polls > 200000) longjmp(s_out, 4);
    for (int i = q_xn; i-- > 0;) if (i < q_xn && !qr(3)) q_do(i);
    uint32_t b = ~s_pend; for (int i = 0; i < q_xn; i++) b &= ~(1u << q_x[i].tag);
    return b;
}
static void q_cmd(spu_context* c, uint32_t v, uint32_t lsa, uint32_t ea, uint32_t n)
{
    const uint32_t t = c->mfc_tag;
    if (v == 0x45) {                                     /* the stop comes behind what the group did before */
        if (ea != 0x1520) longjmp(s_out, 9);
        q_finish(1u << t); s_pend |= 1u << t; c->list_stall_stat |= 1u << t; c->event_status |= 2;
        g_sn_defer = qr(6); g_sn_defer_ctx = g_sn_defer ? c : 0; return;
    }
    if (s_step) printf("    asks %02X tag %u %05X %08X %X\n", v, t, lsa, ea, n);
    if (q_xn == 256 || lsa + n > 0x40000) longjmp(s_out, 10);
    /* Writes are over at once, as in the runtime: two inputs that the job before wrote can make the manager read one
     * of them while its write is still under way. Only their group takes its time. */
    if (v == 0x20) { if (ea < Q_OUT || ea + n > Q_OUT + 0x40000 || lsa < 0x4000) longjmp(s_out, 8); memcpy(q_mem + (ea - Q_IN), c->ls + lsa, n); }
    if (v == 0x40 && lsa >= 0x4000) memset(c->ls + lsa, 0xEE, n);             /* not there until it is done */
    q_x[q_xn].cmd = (uint8_t)v; q_x[q_xn].tag = (uint8_t)t; q_x[q_xn].lsa = lsa; q_x[q_xn].ea = ea; q_x[q_xn].n = n; q_xn++;
}
static uint32_t done_bits(void)
{
    if (s_engine) return q_poll();
    if (++s_polls > 20000) longjmp(s_out, 4); const uint64_t r = mix(s_seed ^ 0x55 ^ s_polls); return s_ready || (r & 3) ? ~0u : (uint32_t)(r >> 8);
}
uint32_t spu_mfc_tags_done(spu_context* c) { (void)c; return done_bits(); }
void spu_wrch(spu_context* c, uint32_t ch, u128 val)
{
    const uint32_t v = val._u32[0];
    switch (ch) {
    case MFC_LSA: c->mfc_lsa = v; return;
    case MFC_EAH: c->mfc_eah = v; return;
    case MFC_EAL: c->mfc_eal = v; return;
    case MFC_Size: c->mfc_size = v; return;
    case MFC_TagID: c->mfc_tag = v & 31; return;
    case MFC_WrTagMask: c->mfc_tag_mask = v; s_masked = 1; return;
    case MFC_WrTagUpdate: if (s_engine && v == 2) q_finish(c->mfc_tag_mask);      /* all of them: the SPU waits */
        if (s_masked) { s_masked = 0; c->mfc_tag_status = done_bits() & c->mfc_tag_mask; } return;
    case SPU_WrEventAck: c->event_status &= ~v; if (!s_engine) note(1, v, 0, 0, 0, 0); return;
    case MFC_WrListStallAck: if (s_engine) { s_pend &= ~(1u << (v & 31)); return; } note(2, v, 0, 0, 0, 0); return;
    case MFC_Cmd: break;
    default: printf("unexpected channel %u\n", ch); exit(4);
    }
    const uint32_t lsa = c->mfc_lsa & 0x3FFFF, ea = c->mfc_eal, n = c->mfc_size;
    if (s_engine && v != 0xD0 && v != 0xB4) { q_cmd(c, v, lsa, ea, n); return; }
    if (v == 0xD0) { memcpy(c->ls + (lsa & 0x3FF80), line(ea & ~127u), 128); c->atomic_stat = 4; if (!s_engine) note(v, lsa, ea, c->mfc_eah, 0, 0); }
    else if (v == 0xB4) {
        const int lost = !(mix(s_seed ^ 0x99 ^ ++s_atoms) & 7);
        if (s_atoms > 4000) longjmp(s_out, 5);
        if (!s_engine) note(v, lsa, ea, (uint32_t)lost, c->mfc_eah, sum_of(c->ls + (lsa & 0x3FF80), 128));
        if (!lost) memcpy(line(ea & ~127u), c->ls + (lsa & 0x3FF80), 128);
        c->atomic_stat = (uint32_t)lost;
    } else {
        const uint32_t m = lsa + n > 0x40000 ? 0x40000 - lsa : n;
        note(v, lsa, ea, n, c->mfc_tag, (v & 0xE0) == 0x20 && lsa >= 0x4000 ? sum_of(c->ls + lsa, m) : 0);
        if (v == 0x40 && lsa == 0xD00 && n == 128) for (uint32_t i = 0; i < 128; i += 8) { const uint64_t e = entry_at(ea + i); be(c->ls + lsa + i, (uint32_t)(e >> 32)); be(c->ls + lsa + i + 4, (uint32_t)e); }
        else if (v == 0x40 && lsa == 0x14C0) for (uint32_t i = 0; i < 16; i += 2) { const uint64_t r = mix(s_seed ^ ea ^ i << 8); c->ls[lsa + i] = 0; c->ls[lsa + i + 1] = (uint8_t)((r & 3) == 0); }
        else if (v == 0x40) for (uint32_t i = 0; i < m; i++) if (lsa + i >= 0x4000) c->ls[lsa + i] = (uint8_t)mix(ea + i);
    }
}
u128 spu_rdch(spu_context* c, uint32_t ch)
{
    switch (ch) {
    case MFC_RdTagStat: return pref(c->mfc_tag_status);
    case MFC_RdAtomicStat: return pref(c->atomic_stat);
    case SPU_RdEventStat: return pref(c->event_status);
    case SPU_RdDec: return pref(s_engine ? 0x7FFF0000u - s_polls * 0x4000u : 0x7FFF0000u);
    case MFC_RdListStallStat: { const uint32_t v = c->list_stall_stat; c->list_stall_stat = 0; return pref(v); }
    default: printf("unexpected read %u\n", ch); exit(4);
    }
}
uint32_t spu_rchcnt(spu_context* c, uint32_t ch) { return ch == MFC_RdListStallStat ? c->list_stall_stat != 0 : 1; }
void gt5p_car_gate_kick(spu_context* c) { if (!s_engine) note(3, c->gpr[0]._u32[0], 0, 0, 0, sum_of(c->ls + 0xDF0, 0x3C0)); }
void gt5p_car_gate_body_end(spu_context* c) { if (!s_engine) note(4, 0, 0, 0, 0, sum_of(c->ls + 0xDF0, 0x700)); }
void gt5p_car_gate_begin(spu_context* c) { if (!s_engine) note(5, rd32(c->ls + 0x12D0), 0, 0, 0, 0); }
void gt5p_car_gate_body(spu_context* c) { if (!s_engine) note(6, rd32(c->ls + 0x12D0), 0, 0, 0, 0); }
void gt5p_car_gate_claim(spu_context* c) { if (!s_engine) note(7, rd32(c->ls + 0x1420), rd32(c->ls + 0x1424), rd32(c->ls + 0x12C0), 0, 0); }
static uint32_t s_gate_calls;
static int s_gating;
int gt5p_car_gate_entry(spu_context* c, int f)
{
    (void)f; if (!s_gating) return 0;
    note(8, c->gpr[4]._u32[0] & 0xFFFF, c->gpr[5]._u32[0], 0, 0, 0);
    if (mix(s_seed ^ 0x77 ^ ++s_gate_calls) & 7) return 0;
    memset(&c->gpr[3], 0, 16); return 1;
}
int gt5p_car_gate_pass(spu_context* c, int f) { (void)f; if (!s_gating) return 0; note(9, c->gpr[62]._u32[0], 0, 0, 0, 0); return !(mix(s_seed ^ 0x78 ^ ++s_gate_calls) & 1); }
static void quiet(uint8_t* ls);
/* A job's code: says what it was given and returns */
void spu_drain_call_impl(spu_context* c, uint32_t ret); static void q_show(const uint8_t* ls);
static void body(spu_context* c)
{
    if (s_engine && (c->pc & 0x3FFFF) == 0x3C000) {      /* the kernel is asked: is another workload to run? */
        const uint32_t v = qr(4) ? rd32(c->ls + 0x1DC) : 99; memset(&c->gpr[3], 0, 16); c->gpr[3]._u32[0] = v; c->gpr[3]._u32[1] = qr(8);
        c->pc = c->gpr[0]._u32[0]; return;
    }
    if (s_engine) {                                      /* reads what it asked for, writes something made from it */
        uint8_t* const ls = c->ls; const uint32_t p = rd32(ls + 0x13A8), s = rd32(ls + LS_SLOT_RUN); uint32_t w[24][2]; const uint32_t n = q_prog(p, w);
        if (s_step) { printf("  job %u in slot %u\n", p, s); q_show(ls); }
        const u128 back = c->gpr[0], sp = c->gpr[1], r3 = c->gpr[3]; const uint32_t open = c->int_enable;
        c->gpr[0] = splat(0x3E100); c->pc = 0x1780; g_spu_trampoline_fn = 0;       /* a job first tells the manager that it runs: that takes the next one */
        c->host_depth++; spu_drain_call_impl(c, 0x3E100); c->host_depth--;
        if (memcmp(&sp, &c->gpr[1], 16) || !c->int_enable) longjmp(s_out, 15);
        c->gpr[0] = back; c->gpr[3] = r3;
        uint64_t h = 0; const uint32_t mine = LS_BUFFERS + s * 64;
        for (int pass = 0; pass < 2; pass++) for (uint32_t i = 0; i < n; i++) {
            if ((w[i][0] >> 9 & 7) != 2 || (pass && !(w[i][0] & 0x1000))) continue;
            const uint32_t b = rd32(ls + mine + (w[i][0] >> 5 & 15) * 4), kb = place_kb(b, ls[LS_PARTMAP + (b & 255) + (w[i][0] & 31)]), size = (w[i][0] >> 18) * 16;
            if (!pass && (w[i][0] & 0x8000)) h = mix(h ^ sum_of(ls + kb * 1024, size));
            if (pass) for (uint32_t j = 0; j < size; j += 8) { const uint64_t v = mix(h ^ i << 20 ^ j); memcpy(ls + kb * 1024 + j, &v, 8); }
            if (qr(4) == 0) q_poll();
        }
        if (s_step) printf("  job %u over, %llX\n", p, h);
        note(10, p, rd32(ls + 0x13A0), c->gpr[3]._u32[0], c->gpr[0]._u32[0], h); note(11, open, 0, 0, 0, 0);
        for (int i = 2; i < 80; i++) c->gpr[i] = splat(0xDEAD0000u + (uint32_t)i);
        c->pc = 0x3280; return;
    }
    static uint8_t t[0x4000]; memcpy(t, c->ls, 0x4000); quiet(t);
    note(10, c->pc, c->gpr[3]._u32[0], c->gpr[4]._u32[0], c->gpr[0]._u32[0], sum_of(t, 0x4000)); note(11, c->int_enable, 0, 0, 0, 0);
    c->pc = c->gpr[0]._u32[0];
}

void spu_indirect_branch(spu_context* c) { if ((c->pc & 0x3FFFF) >= 0x4000 && (c->pc & 0x3FFFF) < 0x3D000) { body(c); return; } g_spu_trampoline_fn = s_fn[(c->pc & 0x3FFFF) >> 2]; if (!g_spu_trampoline_fn) longjmp(s_out, 6); }
static int native_irq(spu_context* c);
/* The manager keeps return addresses at fixed places (0x1580, 0x1590), so an interrupt that comes in the middle of
 * its own loading or claiming, after a job left interrupts on, breaks the lifted code. SPU_SN_DEFER makes that
 * unlikely in the game; here they come where it is safe. */
static int q_safe(uint32_t pc) { return pc >= 0x4000 || pc == 0x2CE8 || pc == 0x22B8 || pc == 0x3280 || pc == 0x2C10 || pc == 0x1780; }
void spu_drain_call_impl(spu_context* c, uint32_t ret)
{
    for (;;) {
        if (s_engine && c->int_enable && (c->event_status & c->event_mask) && q_safe(c->pc & 0x3FFFF)) {      /* spu_take_interrupt */
            if (g_sn_defer) g_sn_defer--;
            else if (!s_mode || !native_irq(c)) {
                u128 r[128]; const uint32_t pc = c->pc, d = c->host_depth; spu_fn f = g_spu_trampoline_fn;
                memcpy(r, c->gpr, sizeof r); c->int_enable = 0; c->pc = 0x22F0; c->gpr[0] = splat(0xA90); g_spu_trampoline_fn = 0;   /* what 0xA2C calls between saving and restoring */
                spu_drain_call_impl(c, 0xA90); c->int_enable = 1;
                memcpy(c->gpr, r, sizeof r); c->pc = pc; g_spu_trampoline_fn = f; c->host_depth = d; continue;
            }
        }
        if (((c->pc ^ ret) & 0x3FFFC) == 0) { g_spu_trampoline_fn = 0; return; }
        if (++s_steps > 200000) longjmp(s_out, 1);
        spu_fn f = g_spu_trampoline_fn; g_spu_trampoline_fn = 0;
        if (!f) f = s_fn[(c->pc & 0x3FFFF) >> 2];
        if (!f) longjmp(s_out, 6);
        if (s_step > 1) printf("      step %05X ret %05X int %u ev %X r0 %05X\n", c->pc, ret, c->int_enable, c->event_status, c->gpr[0]._u32[0]);
        f(c);
        if (s_step) { static uint32_t was[3]; const uint32_t now[3] = { rd32(c->ls + LS_JOBMARK), rd32(c->ls + LS_JOBMARK + 4), rd32(c->ls + LS_JOBMARK + 8) }; if (memcmp(was, now, 12)) { memcpy(was, now, 12); printf("    %05X r0 %05X: job marks %08X%08X%08X run %d save %d int %u\n", c->pc, c->gpr[0]._u32[0], now[0], now[1], now[2], (int)rd32(c->ls + LS_SLOT_RUN), (int)rd32(c->ls + LS_SLOT_SAVE), c->int_enable); } }
    }
}
void spu_stop(spu_context* c) { (void)c; longjmp(s_out, 7); }
void spu_halt(spu_context* c) { (void)c; longjmp(s_out, 7); }
extern void gt5p_wwsjob_spu_recomp_register(void);

/* ---- one case ---- */
static spu_context A, B; static uint8_t s_ls[0x40000]; static u128 s_gpr[128]; static uint32_t s_stall, s_event;
static int run(spu_context* c, int what, int native, uint64_t seed)
{
    static const uint32_t entry[8] = { 0x22C0, 0x1B08, 0x2AB0, 0x3350, 0x22F0, 0x3298, 0x3020, 0x31B0 }, back[8] = { 0x3E000, 0x3E000, 0x3E000, 0x3E000, 0xA90, 0x2C10, 0x3E000, 0x3E000 };
    const int k = __builtin_ctz((unsigned)what);
    memset(c, 0, offsetof(spu_context, ls_store) < sizeof *c ? offsetof(spu_context, ls_store) : 0);
    c->ls = c->ls_store; memcpy(c->ls, s_ls, sizeof s_ls); memcpy(c->gpr, s_gpr, sizeof s_gpr);
    c->event_status = s_event; c->list_stall_stat = s_stall; c->host_depth = 1; c->srr0 = 0x3E000;
    c->mfc_tag_mask = 0x77; c->mfc_tag_status = 0x77;
    c->gpr[0] = splat(0x3E000); if (what == WWS_CLAIM || what == WWS_LAUNCH) c->event_status = 0; if (what == WWS_POLL || what == WWS_SAVE) c->gpr[4] = splat(0x3E000);
    s_seed = seed; s_gate_calls = 0; s_gating = what == WWS_CLAIM; s_polls = s_atoms = s_steps = 0; s_masked = 0; s_n = 0; s_lines = 0; g_spu_trampoline_fn = 0;
    const int e = setjmp(s_out); if (e) return e;
    s_mode = native;
    if (native) {
        int r;
        switch (what) {
        case WWS_POLL: r = gt5p_wws_poll(c, 0); break;
        case WWS_LOAD: r = gt5p_wws_load(c, 0); break;
        case WWS_SAVE: r = gt5p_wws_save(c, 0); break;
        case WWS_DONE: r = gt5p_wws_done(c, 0); break;
        case WWS_IRQ: r = gt5p_wws_irq(c, 0); if (r != -1 || c->pc != 0x3E000 || !c->int_enable) return 90; break;
        case WWS_CLAIM: r = gt5p_wws_claim(c, 0); break;
        case WWS_LAUNCH: r = gt5p_wws_launch(c, 0); break;
        default: r = gt5p_wws_return(c, 0); break;
        }
        return r ? 0 : 91;
    }
    c->pc = entry[k]; spu_fn f = s_fn[entry[k] >> 2]; f(c); spu_drain_call_impl(c, back[k]);
    return 0;
}
static void quiet(uint8_t* ls)       /* what nothing reads */
{
    static const uint16_t lanes[] = { 0x1290, 0x12C0, 0x13B0, 0x13C0, 0x13E0, 0x14A0, 0x14D0, 0x14F0, 0x1310, 0x1320 }, whole[] = { 0x14E0, 0x1510, 0x1580, 0x1590, 0x15A0, 0x15B0, 0x15C0, 0x1640, 0x1650, 0x1660 };
    for (int i = 0; i < 10; i++) memset(ls + lanes[i] + 4, 0, 12);
    for (int i = 0; i < 10; i++) memset(ls + whole[i], 0, 16);
}
static uint64_t s_r; static void make_up(int what); static uint32_t rnd(uint32_t n);
/* A whole queue, with the lifted loop or the native one; mask: which pieces may be native */
static uint64_t q_final, q_part[4]; static uint8_t q_was[0x80000]; static uint32_t q_jobs; static uint8_t q_low[0x4000];
static int queue(spu_context* c, int native, int mask, uint64_t seed, uint64_t timing)
{
    memset(c, 0, offsetof(spu_context, ls_store) < sizeof *c ? offsetof(spu_context, ls_store) : 0);
    c->ls = c->ls_store; memcpy(c->ls, s_ls, sizeof s_ls); memcpy(c->gpr, s_gpr, sizeof s_gpr);
    c->host_depth = 1; c->event_mask = 2; c->mfc_tag_mask = 0; s_seed = seed; q_t = timing; q_c = c; q_xn = 0; s_pend = 0; g_sn_defer = 0; s_gating = 0; s_engine = 1;
    s_polls = s_atoms = s_steps = 0; s_masked = 0; s_n = 0; s_lines = 0; g_spu_trampoline_fn = 0; s_ready = 0; s_hd = 0;
    for (uint32_t i = 0; i < sizeof q_mem; i += 8) { const uint64_t v = mix(seed ^ i); memcpy(q_mem + i, &v, 8); }
    q_n = 6 + qh(0, 40, 26); s_list = 0x01C00000u; const uint32_t hd = rd32(c->ls + 0x13F0);
    const int e = setjmp(s_out); if (e) { s_engine = 0; s_mode = 0; s_mask = WWS_ALL; return e; }
    uint8_t* h = line(hd); memset(h, 0, 128); be(h + 0x30, s_list); memset(h + 0x44, 0xFF, 12); be(h + 12, 1);
    uint8_t* k = line(Q_CNT); memset(k, 0, 128); for (uint32_t p = 0; p < q_n; p++) if (q_type(p) == 1 && q_counts(p)) k[p / 8 * 16 + 1]++;
    for (int i = 0; i < 8; i++) { k[i * 16 + 2] = (uint8_t)rd32(c->ls + 0x1400); k[i * 16 + 3] = 3; }
    s_mode = native; s_mask = mask;
    for (int round = 0;; round++) {
        if (round > 64) longjmp(s_out, 12);
        if (!(native && (mask & WWS_MAIN) && gt5p_wws_main(c, 0))) { c->pc = 0x2C10; spu_fn f = s_fn[0x2C10 >> 2]; f(c); spu_drain_call_impl(c, 0x2CF0); }
        if (c->int_enable) longjmp(s_out, 13);
        if (qr(2)) memcpy(c->ls, s_ls, 0x4000);            /* started again, loaded afresh or as it was left */
        wrsplat(c->ls + LS_SLOT_NEXT, 0); wrsplat(c->ls + LS_SLOT_LAST, 2); wrsplat(c->ls + 0x14A0, 0);
        const uint32_t at = rd16(line(hd) + 0x42); if (q_type(at) == 0) break;
    }
    s_engine = 0; s_mode = 0; s_mask = WWS_ALL;
    q_finish(~0u);                                       /* a stop left over is of no concern to anybody */
    memcpy(q_low, c->ls, sizeof q_low); q_jobs = s_n / 2;
    q_part[0] = sum_of(q_mem, 0x40000); q_part[1] = sum_of(q_mem + 0x40000, 0x40000); q_part[2] = sum_of(line(hd), 128); q_part[3] = sum_of(line(Q_CNT), 128);
    q_final = sum_of(q_mem, sizeof q_mem) ^ mix(sum_of(line(hd), 128)) ^ mix(sum_of(line(Q_CNT), 128) + 1);
    return 0;
}
static void q_show(const uint8_t* ls)
{
    printf("    slots next %d load %d run %d save %d last %d, pend %X, event %X, moves %d, marks", (int)rd32(ls + LS_SLOT_NEXT), (int)rd32(ls + LS_SLOT_LOAD), (int)rd32(ls + LS_SLOT_RUN), (int)rd32(ls + LS_SLOT_SAVE), (int)rd32(ls + LS_SLOT_LAST), s_pend, q_c->event_status, q_xn);
    for (int i = 0; i < 24; i++) printf("%s%08X", i % 8 ? "" : " ", rd32(ls + LS_JOBMARK + i * 4)); printf("\n    program");
    for (int i = 0; i < 26; i += 2) printf(" %08X:%08X", rd32(ls + 0xC00 + i * 4), rd32(ls + 0xC04 + i * 4)); printf("\n");
    for (int k = 0; k < 3; k++) { printf("    slot %d: %08X %08X %08X %08X, buffers", k, rd32(ls + LS_SLOTS + k * 32), rd32(ls + LS_SLOTS + k * 32 + 4), rd32(ls + LS_SLOTS + k * 32 + 8), rd32(ls + LS_SLOTS + k * 32 + 12));
        for (int i = 0; i < 3; i++) printf(" %08X", rd32(ls + LS_BUFFERS + k * 64 + i * 4)); printf(", parts"); for (int i = 0; i < 12; i++) printf(" %08X:%08X", rd32(ls + LS_PART + k * 256 + i * 8), rd32(ls + LS_PART + k * 256 + i * 8 + 4)); printf("\n"); }
}
static uint64_t q_ran, q_same, q_control, q_left[3];
static int queues(long n, uint32_t part)
{
    static const struct { const char* name; int native, mask; } way[3] = { { "native loop", 1, WWS_ALL }, { "native pieces", 1, 63 }, { "native loop alone", 1, WWS_MAIN } };
    int bad = 0;
    for (long i = 0; i < n && bad < 12; i++) {
        s_r = mix((uint64_t)i + ((uint64_t)part << 40) + (77ull << 56)); const uint64_t seed = mix(s_r); make_up(WWS_CLAIM);
        uint8_t* ls = s_ls;
        memset(ls + 0xC00, 0, 0xBB0 - 0x3B0); memset(ls + LS_PARTMAP, 0xFF, 0x60); memset(ls + LS_JOBMARK, 0, 0x80);
        for (uint32_t s = 0; s < 3; s++) { memset(ls + LS_SLOTS + s * 32, 0, 32); wr32(ls + LS_SLOTS + s * 32 + 8, 0xFFFF); }
        wrsplat(ls + LS_SLOT_NEXT, 0); wrsplat(ls + LS_SLOT_LOAD, ~0u); wrsplat(ls + LS_SLOT_RUN, ~0u); wrsplat(ls + LS_SLOT_SAVE, ~0u); wrsplat(ls + LS_SLOT_LAST, 2);
        wrsplat(ls + 0x13F0, 0x019E1700u); wrsplat(ls + 0x1400, rnd(16)); wrsplat(ls + 0x1330, rnd(6)); wrsplat(ls + 0x14A0, 0); wrsplat(ls + 0x14D0, 0); wr32(ls + 0xDD0, 0); ls[0x175] = 0;
        wr32(ls + 0x1E4, 0x3C000); wr32(ls + 0x1DC, 6); wrsplat(ls + 0x1550, 1 + rnd(3)); wrsplat(ls + 0x1540, 0);
        const int a = queue(&A, 0, WWS_ALL, seed, mix(seed ^ 1)); if (a) { q_left[0]++; if (q_left[0] < 4) printf("  the lifted code ended a queue with %d (%llX, %u jobs) at %05X, r0 %05X, polls %u, state %X\n", a, (unsigned long long)seed, s_n / 2, A.pc, A.gpr[0]._u32[0], s_polls, rd32(A.ls + LS_STATE)); if (getenv("WWS_SHOW")) { q_show(A.ls); const uint32_t cb = rd32(A.ls + 0x1320); printf("    code at %05X: %08X %08X %08X %08X %08X, wanted %08X\n", cb, rd32(A.ls + cb), rd32(A.ls + cb + 4), rd32(A.ls + cb + 8), rd32(A.ls + cb + 12), rd32(A.ls + cb + 16), (uint32_t)0); } continue; }
        static rec la[LOGN]; const uint32_t na = s_n; memcpy(la, s_log, na * sizeof(rec)); const uint64_t fin = q_final; uint64_t part0[4]; memcpy(part0, q_part, sizeof part0); memcpy(q_was, q_mem, sizeof q_was); uint8_t hdr[128]; memcpy(hdr, line(rd32(A.ls + 0x13F0)), 128); q_ran += q_jobs;
        const int b = queue(&A, 0, WWS_ALL, seed, mix(seed ^ 2));      /* the lifted code again, with other timing: is the result one that can be compared? */
        if (b || na != s_n || memcmp(la, s_log, na * sizeof(rec)) || fin != q_final) { q_control++; if (q_control < 4) { uint32_t d = 0; while (d < na && d < s_n && !memcmp(&la[d], &s_log[d], sizeof(rec))) d++;
            printf("  the lifted code itself differs with other timing (%d, %llX): jobs %u %u, first at %u: %X %X %X %X %llX / %X %X %X %X %llX\n", b, (unsigned long long)seed, na / 2, s_n / 2, d, la[d].a, la[d].b, la[d].c, la[d].d, la[d].sum, s_log[d].a, s_log[d].b, s_log[d].c, s_log[d].d, s_log[d].sum);
            if (na == s_n) { printf("    same: read %d written %d list %d counters %d\n", part0[0] == q_part[0], part0[1] == q_part[1], part0[2] == q_part[2], part0[3] == q_part[3]); for (uint32_t j = 0; j < sizeof q_mem; j += 0x2000) if (memcmp(q_mem + j, q_was + j, 0x2000)) printf("    %05X", j); const uint8_t* l = line(rd32(A.ls + 0x13F0)); for (int j = 0; j < 128; j++) if (l[j] != hdr[j]) printf("    list+%X %02X %02X", j, hdr[j], l[j]); printf("\n"); }
            uint32_t w[24][2]; for (int j = -2; j <= 0; j++) { const uint32_t p = la[d].a + j; if ((int)p < 0) continue; const uint32_t n = q_prog(p, w); printf("    job %u:", p); for (uint32_t i = 0; i < n; i++) printf(" %08X:%08X", w[i][0], w[i][1]); printf("\n"); } } continue; }
        for (int w = 0; w < 3; w++) {
            const int r = queue(&B, way[w].native, way[w].mask, seed, mix(seed ^ (3 + w)));
            if (r || na != s_n || memcmp(la, s_log, na * sizeof(rec)) || fin != q_final) { bad++; uint32_t d = 0; while (d < na && d < s_n && !memcmp(&la[d], &s_log[d], sizeof(rec))) d++;
                printf("  DIFFERENT queue, %s, seed %llX: ended with %d, %u and %u jobs, first difference at job %u, memory %s\n", way[w].name, (unsigned long long)seed, r, na / 2, s_n / 2, d / 2, fin == q_final ? "the same" : "differs"); }
            else q_same++;
        }
    }
    printf("  queues: %llu jobs, %llu runs the same, %d different; left out: %llu the lifted code does not end, %llu depend on timing\n", q_ran, q_same, bad, q_left[0], q_control);
    return bad;
}
static int s_bad, s_diffs; static uint64_t s_same[9], s_gaveup[9], s_cmds[9], s_ended[9][8];
static void one(int what, uint64_t seed, const char* from)
{
    const int k = __builtin_ctz((unsigned)what);
    const int ea = run(&A, what, 0, seed);
    if (ea) { s_gaveup[k]++; s_ended[k][ea & 7]++; return; }     /* an altered state the manager itself does not survive */
    static rec la[LOGN]; const uint32_t na = s_n; memcpy(la, s_log, na * sizeof(rec)); const uint32_t pa = s_polls;
    const int eb = run(&B, what, 1, seed);
    int bad = 0; char t[400] = "";
    if (eb) { bad = 1; snprintf(t, sizeof t, "native ended with %d", eb); }
    if (!bad && (na != s_n || memcmp(la, s_log, na * sizeof(rec)))) {
        uint32_t i = 0; while (i < na && i < s_n && !memcmp(&la[i], &s_log[i], sizeof(rec))) i++;
        bad = 1; snprintf(t, sizeof t, "commands: %u and %u, first difference at %u: %X %X %X %X %X / %X %X %X %X %X", na, s_n, i,
                          la[i].what, la[i].a, la[i].b, la[i].c, la[i].d, s_log[i].what, s_log[i].a, s_log[i].b, s_log[i].c, s_log[i].d);
    }
    if (!bad && what != WWS_LAUNCH && what != WWS_CLAIM && pa != s_polls) { bad = 1; snprintf(t, sizeof t, "polls %u and %u", pa, s_polls); }
    if (!bad) {
        quiet(A.ls); quiet(B.ls);
        if (memcmp(A.ls, B.ls, 0x40000)) { uint32_t i = 0, n = 0; while (A.ls[i] == B.ls[i]) i++; for (uint32_t j = 0; j < 0x40000; j++) n += A.ls[j] != B.ls[j];
            bad = 1; snprintf(t, sizeof t, "local store: %u bytes, first at %05X (%08X, %08X)", n, i, rd32(A.ls + (i & ~3u)), rd32(B.ls + (i & ~3u))); }
    }
    if (!bad && what < WWS_IRQ && A.gpr[3]._u32[0] != B.gpr[3]._u32[0]) { bad = 1; snprintf(t, sizeof t, "result %08X, %08X", A.gpr[3]._u32[0], B.gpr[3]._u32[0]); }
    if (!bad && (memcmp(&A.gpr[80], &B.gpr[80], 48 * 16) || memcmp(&A.gpr[1], &B.gpr[1], 16))) { bad = 1; snprintf(t, sizeof t, "a kept register"); }
    if (!bad && what == WWS_IRQ && memcmp(B.gpr, s_gpr, sizeof s_gpr) && memcmp(&B.gpr[1], &s_gpr[1], 127 * 16)) { bad = 1; snprintf(t, sizeof t, "the interrupt changed a register"); }
    if (!bad && ((what < WWS_CLAIM && (A.mfc_tag_mask != B.mfc_tag_mask || A.mfc_tag_status != B.mfc_tag_status)) || A.event_status != B.event_status || A.list_stall_stat != B.list_stall_stat)) { bad = 1; snprintf(t, sizeof t, "channels"); }
    if (bad) { s_bad++; if (s_diffs++ < 12) { printf("  DIFFERENT piece %d, %s, seed %llX: %s\n   ", what, from, (unsigned long long)seed, t); for (int i = 0; i < 24; i++) printf(" %X", rd32(s_ls + LS_SLOTS + i * 4)); printf(", save %d\n", (int)rd32(s_ls + LS_SLOT_SAVE)); if (getenv("WWS_SHOW")) { q_c = &A; q_show(s_ls); q_show(A.ls); q_show(B.ls); } } }
    else { s_same[k]++; s_cmds[k] += na; }
}

/* ---- made-up states ---- */
static uint64_t s_r; static uint32_t rnd(uint32_t n) { s_r = s_r * 6364136223846793005ull + 1442695040888963407ull; return (uint32_t)(mix(s_r) % n); }
static uint32_t ea_some(void) { return 0x40000000u + rnd(12) * 0x4000 + (rnd(8) ? 0 : 0x30000000u); }
static void make_up(int what)
{
    uint8_t* ls = s_ls;
    for (uint32_t i = 0x4000; i < 0x40000; i += 4) wr32(ls + i, (uint32_t)mix(i));
    const uint32_t cur = rnd(3), prev = cur ? cur - 1 : 2; uint32_t kb[3][4], each[3][4], num[3][4], nb[3];
    memset(ls + 0xC00, 0, 0x130 - 0x30); memset(ls + LS_BUFFERS, 0, 0xC0); memset(ls + LS_PART, 0, 0x300); memset(ls + LS_PARTMAP, 0xFF, 0x60);
    for (int i = 0; i < 6; i++) wrm(ls + LS_JOBMARK + i * 16, 0);
    const int alike = rnd(3);
    for (uint32_t s = 0; s < 3; s++) {
        uint32_t p = 0, at = 16; nb[s] = 1 + rnd(4);
        if (s && alike) nb[s] = nb[0];
        for (uint32_t b = 0; b < nb[s]; b++) {
            each[s][b] = 1 + rnd(24); num[s][b] = 1 + rnd(4); kb[s][b] = at;
            if (s && alike) { each[s][b] = each[0][b]; num[s][b] = num[0][b]; kb[s][b] = kb[0][b]; }
            if (rnd(12) == 0) kb[s][b] = rnd(256);
            at += each[s][b] * num[s][b];
            wr32(ls + LS_BUFFERS + s * 64 + b * 4, kb[s][b] << 24 | each[s][b] << 16 | (num[s][b] | (rnd(2) << 7)) << 8 | (s * 32 + p));
            for (uint32_t i = 0; i < num[s][b]; i++, p++) {
                uint8_t* e = ls + LS_PART + s * 256 + p * 8; const uint32_t kind = rnd(6);
                uint32_t f = kind == 0 ? 0 : kind < 3 ? P_FREE : P_OUTPUT * rnd(2) | P_WRITE * rnd(2) | P_HANDED * rnd(2) | P_SHARED * rnd(2) | rnd(3) * rnd(32) << 22 | rnd(0x400) << 8;
                if (s == cur && what == WWS_LOAD && rnd(3)) f = P_FREE;
                wr32(e, f | rnd(256)); if (!f && rnd(2)) wr32(e, 0);
                wr32(e + 4, (rnd(3) ? ea_some() : 0) | b);
                if (rnd(2)) set_marks(ls + LS_BUFMARK, marks_for(kb[s][b] + i * each[s][b], each[s][b]));
                if (rnd(6) == 0) set_marks(ls + LS_OUTMARK, marks_for(kb[s][b] + i * each[s][b], each[s][b]));
                if (rnd(6) == 0) set_marks(ls + LS_JOBMARK, marks_for(kb[s][b] + i * each[s][b], each[s][b]));
                ls[LS_PARTMAP + s * 32 + p] = (uint8_t)rnd(num[s][b]);
            }
        }
        uint8_t* q = ls + LS_SLOTS + s * 32;
        wr32(q, rnd(4) ? 0x019E1700u + (rnd(2) << 7) + rnd(3) : 0); wr16(q + 4, s * 32 + p); wr16(q + 6, rnd(3) ? 0xFFFF : 0); wr32(q + 8, rnd(5) ? rnd(600) : 0xFFFF);
        const uint32_t nd = rnd(5); wr32(q + 12, nd); for (uint32_t i = 0; i < 4; i++) wr32(q + 16 + i * 4, rnd(3) ? 0x01A00000u + rnd(6) * 2 + rnd(4) * 128 : 0);
        if (rnd(3) == 0) wrsplat(ls + LS_PARTS, s * 32 + p);
    }
    wrsplat(ls + LS_SLOT_LOAD, rnd(6) ? cur : rnd(2) ? ~0u : rnd(3)); wrsplat(ls + LS_SLOT_RUN, rnd(3)); wrsplat(ls + LS_SLOT_SAVE, (what != WWS_IRQ || rnd(3)) ? rnd(3) : ~0u); wrsplat(ls + LS_SLOT_LAST, rnd(3));
    if (what == WWS_IRQ || what == WWS_RETURN) wrsplat(ls + LS_SLOT_LOAD, cur);
    wrsplat(ls + LS_STATE, rnd(4)); wrsplat(ls + LS_AGE, rnd(1000)); wrsplat(ls + LS_PARTS_LEFT, 32); wrsplat(ls + LS_TAGS, rnd(0x7FFFFFFF) | rnd(65536) << 16);
    wrsplat(ls + 0x1330, rnd(6)); wr32(ls + 0x1420, rnd(0x7FFFFFFF)); wr32(ls + 0x1424, ea_some());
    wr32(ls + 0x1C0, 0); wr32(ls + 0x1C4, 0x01B00000u);
    /* the program: reserve, parts, counters, give up, end */
    uint32_t at = 0xC00 + rnd(2) * 8;
    if (rnd(3) == 0) { const uint32_t b = nb[cur] < 15 ? nb[cur] : 14; wr32(ls + at, 1u << 9 | b << 5); wr32(ls + at + 4, rnd(230) << 24 | (1 + rnd(8)) << 16 | (1 + rnd(3)) << 8); at += 8; }
    for (uint32_t i = rnd(7); i; i--) {
        const uint32_t b = rnd(10) ? rnd(nb[cur]) : rnd(16), units = rnd(5) ? rnd(300) : rnd(0x3FFF);
        const uint32_t w0 = units << 18 | rnd(5) / 4 << 16 | (rnd(5) != 0) << 15 | (rnd(4) == 0) << 14 | rnd(4) << 12 | 2u << 9 | b << 5 | rnd(4);
        wr32(ls + at, rnd(9) ? w0 : 0); wr32(ls + at + 4, ea_some() | rnd(8)); at += 8;
    }
    for (uint32_t i = rnd(4); i; i--, at += 8) { wr32(ls + at, 4u << 9 | rnd(32)); wr32(ls + at + 4, 0x01A00000u + rnd(512) * 2); }
    if (rnd(2)) { wr32(ls + at, 3u << 9); wr32(ls + at + 4, 1 + rnd(15)); at += 8; }
    wr32(ls + at, (rnd(9) ? 5u : 6u + rnd(2)) << 9 | rnd(nb[cur]) << 5 | rnd(3)); wr32(ls + at + 4, rnd(1 << 30));
    for (int i = 0; i < 128; i++) for (int j = 0; j < 4; j++) s_gpr[i]._u32[j] = (uint32_t)mix(i * 4 + j);
    s_gpr[1] = splat(0x3D000); s_gpr[3] = splat(what == WWS_POLL ? 1u << rnd(32) : prev); s_gpr[4] = splat(cur); s_gpr[5] = splat(0xC00);
    if (what == WWS_CLAIM || what == WWS_LAUNCH) {
        const uint32_t hd = 0x019E1700u, q = rnd(3), code = 0x4000 + rnd(200) * 1024;
        wrsplat(ls + 0x13F0, hd); wrsplat(ls + 0x1400, rnd(16)); wrsplat(ls + LS_SLOT_NEXT, rnd(3)); wrsplat(ls + 0x1540, 7);
        wrsplat(ls + 0x1320, code); wr32(ls + code + 16, 0x100 + rnd(64) * 4); for (int i = 0; i < 4; i++) wr32(ls + 0x13D0 + i * 4, rnd(16));
        wrsplat(ls + 0x14D0, rnd(3) ? 0 : 0x01A00000u + rnd(8) * 2); wrsplat(ls + 0x14A0, 0); if (what == WWS_LAUNCH) wrsplat(ls + LS_SLOT_LOAD, cur);
        s_hd = hd; s_q = q; s_list = 0x01C00000u + rnd(16) * 8;
    }
    s_event = 2; s_stall = what == WWS_IRQ ? (rnd(12) ? rnd(2) | rnd(2) << 3 | rnd(2) << 5 | rnd(2) << 6 : 0) : 0;
}
int main(int argc, char** argv)
{
    setvbuf(stdout, 0, _IONBF, 0);     s_step = getenv("WWS_STEP") ? atoi(getenv("WWS_STEP")) : 0; _putenv("SPU_WRCH_INLINE=0"); _putenv("SPU_FAST=1");
    static uint8_t img[0x3000]; FILE* f = fopen(argv[1], "rb"); if (!f) return 2;
    const size_t n = fread(img, 1, sizeof img, f); fclose(f);
    const long rounds = atol(argv[2]); const char* only = getenv("WWS_ONLY");
    s_mode = 0; gt5p_wwsjob_spu_recomp_register();
    memcpy(s_ls + 0xA00, img, n);
    const uint32_t part = argc > 4 ? (uint32_t)atoi(argv[4]) : 0;
    for (int k = 0; k < 8; k++) {
        if (only && atoi(only) != 1 << k) continue;
        for (long i = 0; i < rounds; i++) {
            memset(s_ls, 0, 0xA00); memcpy(s_ls + 0xA00, img, n);
            s_r = mix((uint64_t)i * 8 + (uint64_t)k + ((uint64_t)part << 40)); const uint64_t seed = mix(s_r);
            make_up(1 << k); s_ready = rnd(2); one(1 << k, seed, "made up");
        }
    }
    if (!only || atoi(only) == WWS_MAIN) s_bad += queues(rounds / 20, part);
    if (argc > 3 && *argv[3] && (f = fopen(argv[3], "rb"))) {      /* recorded in the game, as they were and altered */
        uint32_t h[8]; long states = 0;
        while (fread(h, sizeof h, 1, f) == 1 && h[0] == 0x53575731u) {
            u128 g[8]; static uint8_t low[0x4000]; if (fread(g, 16, 8, f) != 8 || fread(low, 1, 0x4000, f) != 0x4000) break;
            if (h[1] > WWS_LAUNCH) continue;                 /* the main loop: needs the memory around it, see queues() */
            if (only && (uint32_t)atoi(only) != h[1]) continue;
            for (uint32_t i = 0x4000; i < 0x40000; i += 4) wr32(s_ls + i, (uint32_t)mix(i));
            for (int i = 0; i < 128; i++) for (int j = 0; j < 4; j++) s_gpr[i]._u32[j] = (uint32_t)mix(i * 4 + j);
            memcpy(s_gpr, g, sizeof g); s_gpr[1] = splat(0x3D000);
            for (int v = 0; v < 40; v++) {
                memcpy(s_ls, low, 0x4000); if (h[1] == WWS_LAUNCH) wr32(s_ls + ((rd32(low + 0x1320) + 16) & 0x3FFFC), 0x100);
                s_r = mix((uint64_t)states * 64 + (uint64_t)v + ((uint64_t)part << 40)); s_stall = h[3]; s_event = h[4]; s_ready = v < 2 || rnd(2);
                s_hd = h[1] == WWS_CLAIM ? rd32(low + 0x13F0) : 0; s_q = rnd(3); s_list = 0x01E00000u + rnd(16) * 8;      /* the list itself is not in the recording */
                for (int a = v < 8 ? 0 : 1 + (int)rnd(4); a; a--) { static const uint16_t w[5][2] = { { 0xC00, 0x40 }, { 0xDF0, 0x3C0 }, { 0x11B0, 0x60 }, { 0x1230, 0x60 }, { 0x1440, 0x60 } }; const uint32_t q = rnd(5); s_ls[w[q][0] + rnd(w[q][1])] ^= (uint8_t)(1u << rnd(8)); }
                int odd = 0;                             /* more than 32 parts, or half a counter: tables run into each other */
                for (uint32_t k = 0; k < 3; k++) { const uint8_t* q = s_ls + LS_SLOTS + k * 32; odd |= rd16(q + 4) > k * 32 + 32; for (int j = 16; j < 32; j += 4) odd |= rd32(q + j) & 1; }
                for (uint32_t o = 0xC00; o < 0xD00; o += 8) odd |= (rd32(s_ls + o) >> 9 & 7) == 1 && (rd32(s_ls + o + 4) >> 8 & 127) > 32;
                for (uint32_t o = LS_BUFFERS; o < LS_BUFFERS + 0xC0; o += 4) odd |= (rd32(s_ls + o) >> 8 & 127) > 32;
                if (odd && v >= 8) continue;
                one((int)h[1], mix(s_r ^ 7), v < 8 ? "recorded" : "altered");
            }
            states++;
        }
        fclose(f); printf("  %ld recorded states\n", states);
    }
    static const char* nm[8] = { "poll", "load program", "save", "job done", "interrupt", "job returned", "claim", "launch" };
    for (int k = 0; k < 8; k++) printf("  %-13s %8llu the same, %8llu commands, %llu not survived by the lifted code (%llu %llu %llu %llu %llu %llu %llu)\n", nm[k], s_same[k], s_cmds[k], s_gaveup[k], s_ended[k][1], s_ended[k][2], s_ended[k][3], s_ended[k][4], s_ended[k][5], s_ended[k][6], s_ended[k][7]);
    printf("%s: %d different\n", s_bad ? "FAILED" : "ok", s_bad);
    return s_bad != 0;
}
