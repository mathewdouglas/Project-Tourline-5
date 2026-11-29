/*
 * gt5p_native_skin.c -- the car render job's vertex skinning as native code.
 * Included at the end of gt5p_native_cull.c (it shares its interrupt gate); not a
 * separate translation unit.
 *
 * Body b0196FF40 (workload 4) skins each batch's vertices with a software-pipelined
 * routine reached by `bisl` from 0x8EE4: entry 0xC740 (positions only), 0xC760
 * (positions and normals) or 0xC778 (a third table variant, never entered at Monza:
 * left to the lifted code). Its setup (0xC790) chooses each group's blocks through
 * code-address rows (0x116F0..0x117A0); the stream format and the arithmetic were
 * derived from the lifted code with scripts/diag/spu_symbolic.py and checked against
 * every captured Monza call (docs/progress-gt5.md, 2026-11-30).
 *
 * Inputs: r3 the bone table (a bone is three row quads, 3x4 floats), r4 weight quads
 * (one weight per vertex of a group per bone or step), r5 a stream of halfwords (a
 * bone's byte offset; bit 2 set = another bone follows), r6 a stream of 4-halfword
 * steps (one bone per vertex; lane 3's bit 2 = another step follows), r7 one control
 * byte per group of four vertices, r8 the positions and r9 the normals (16 bytes a
 * vertex, rewritten in place). Control (low four bits): 6 a weighted blend of shared
 * bones, 10 a weighted blend of a bone per vertex, 4 one shared bone, 2 one bone per
 * vertex, 0 the previous one-bone group's matrices again, 8/12/14 the end.
 * Each vertex: p' = M p (x, z, then y terms on the translation), and for 0xC760
 * n' = normalize(cofactor(M) n) through frsqest + fi; n.w is kept, p.w gets the
 * pipeline's leftovers (reproduced). One-bone groups round their cofactors the
 * other way round from blended ones (both reproduced).
 *
 * gt5p_skin_c740 / gt5p_skin_c760 (spu_native_hooks, "RET") check everything first
 * and change nothing unless the whole call can be done: an odd control or flag value
 * (the lifted code would branch to a computed address), a repeat after a blended
 * group (the lifted code then reads leftovers of another layout), no groups, an
 * unaligned or wrapping range (the setup primes the first per-vertex step from the
 * unrotated quad at r6, so r6 must start a quad, as every captured call's does), any overlap between what is written (outputs, the
 * routine's stack frame) and what is read, more than 64 bones in a group, or an
 * interrupt pending at entry (nc_irq_gate). Then it writes the outputs and the
 * frame's 50 saved quads as the routine does, and returns through r0. If a NaN reaches
 * an output or a normal's length, the outputs are put back and the call declined (see
 * sk_hook). The routine's
 * volatile registers r2 and r4-r79 are not reproduced: its caller (0x8EE8) and the
 * stage loop it returns to (0x5548 -> 0x53D8) write each of them before any read;
 * r3, r80-r127 and r1 are left as the routine leaves them (unchanged).
 *
 * GT5P_NATIVE_SKIN=1 enables it (default off: at Monza it runs ~95% of its native calls through
 * the resume path, but the A/B showed no measurable workload-4 or FPS change; the car list barely
 * reaches it). GT5P_NATIVE_SKIN_STATS=1: every
 * ~10 s, calls done natively per entry, groups, and declines by reason ([native-skin]).
 * Test: scripts/test/native_skin.py (captured states and expansions, both modes:
 * local store and every register but r2 and r4-r79 the same as the lifted run).
 */

typedef struct { uint32_t r1, r3, r4, r5, r6, r7, r8, r9; int variant; } sk_args;
typedef struct { uint32_t groups; uint8_t kind[4096]; } sk_plan;

static inline __m128 sk_ld(const uint8_t* p)
{
    const __m128i bswap = _mm_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12);
    return _mm_castsi128_ps(_mm_shuffle_epi8(_mm_load_si128((const __m128i*)p), bswap));
}
static inline void sk_st(uint8_t* p, __m128 v)
{
    const __m128i bswap = _mm_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12);
    _mm_store_si128((__m128i*)p, _mm_shuffle_epi8(_mm_castps_si128(v), bswap));
}
static inline void sk_st_q(uint8_t* ls, uint32_t a, const u128* q)
{
    __m128 v; memcpy(&v, q, 16);
    sk_st(ls + (a & 0x3FFF0u), v);
}
static inline __m128 sk_splat(__m128 v, int j)
{
    switch (j) {
    case 0: return _mm_shuffle_ps(v, v, 0x00);
    case 1: return _mm_shuffle_ps(v, v, 0x55);
    case 2: return _mm_shuffle_ps(v, v, 0xAA);
    default: return _mm_shuffle_ps(v, v, 0xFF);
    }
}
static inline uint32_t sk_hw(const uint8_t* ls, uint32_t p)
{
    p &= 0x3FFFEu;
    return ((uint32_t)ls[p] << 8) | ls[p + 1];
}
/* the shared stream's address word is (previous halfword : this one), read from the quad
 * holding p + 2 rotated by p: the previous halfword is at p - 2, or at p + 14 when p starts
 * a quad. Only its two low bits reach the 18-bit address. */
static inline uint32_t sk_hioff(const uint8_t* ls, uint32_t p)
{
    return (sk_hw(ls, (p & 15u) ? p - 2u : p + 14u) & 3u) << 16;
}

/* the double-rounded arithmetic of the plain lifted copy: (float)((double)a * b + c) */
static inline __m128 sk_fma_d(__m128 a, __m128 b, __m128 c)
{
    const __m128d lo = _mm_add_pd(_mm_mul_pd(_mm_cvtps_pd(a), _mm_cvtps_pd(b)), _mm_cvtps_pd(c));
    const __m128d hi = _mm_add_pd(_mm_mul_pd(_mm_cvtps_pd(_mm_movehl_ps(a, a)), _mm_cvtps_pd(_mm_movehl_ps(b, b))),
                                  _mm_cvtps_pd(_mm_movehl_ps(c, c)));
    return _mm_movelh_ps(_mm_cvtpd_ps(lo), _mm_cvtpd_ps(hi));
}
static inline __m128 sk_neg(__m128 v) { return _mm_xor_ps(v, _mm_set1_ps(-0.0f)); }

#define SK_NAME sk_run_double
#define SK_TARGET __attribute__((target("sse4.1")))
#define SK_FMA(a, b, c) sk_fma_d((a), (b), (c))
#define SK_FMS(a, b, c) sk_fma_d((a), (b), sk_neg(c))
#define SK_FNMS(a, b, c) sk_fma_d((a), sk_neg(b), (c))
#include "gt5p_native_skin_kernel.h"
#undef SK_NAME
#undef SK_TARGET
#undef SK_FMA
#undef SK_FMS
#undef SK_FNMS
#define SK_NAME sk_run_fused
#define SK_TARGET __attribute__((target("sse4.1,fma")))
#define SK_FMA(a, b, c) _mm_fmadd_ps((a), (b), (c))
#define SK_FMS(a, b, c) _mm_fmsub_ps((a), (b), (c))
#define SK_FNMS(a, b, c) _mm_fnmadd_ps((a), (b), (c))
#include "gt5p_native_skin_kernel.h"
#undef SK_NAME
#undef SK_TARGET
#undef SK_FMA
#undef SK_FMS
#undef SK_FNMS

enum { SK_DONE_V0, SK_DONE_V1, SK_GROUPS, SK_D_IRQ, SK_D_CTRL, SK_D_FLAG, SK_D_REPEAT, SK_D_EMPTY,
       SK_D_RANGE, SK_D_OVERLAP, SK_D_LONG, SK_D_NAN, SK_NSTAT };
static int g_sk_on = -1, g_sk_stats;
static volatile long long s_sk_n[SK_NSTAT];
#ifdef NC_SKIN_TEST
static long long s_sk_test[SK_NSTAT];   /* scripts/test/native_skin.py: counts for this process */
#endif
static __attribute__((noinline)) int sk_init(void)
{
    const char* e = getenv("GT5P_NATIVE_SKIN");
    const char* st = getenv("GT5P_NATIVE_SKIN_STATS");
    int on = e && e[0] == '1';   /* default off: no measured gain yet (progress-gt5.md, 2026-11-30) */
#ifdef NC_SKIN_TEST
    if (!e) on = 1;              /* the offline test runs it unless told otherwise */
#endif
#if defined(NC_FORCE_OFF) || defined(NC_SKIN_FORCE_OFF)
    on = 0;
#endif
    g_sk_stats = st && st[0] == '1';
    g_sk_on = on;
    return on;
}
static void sk_note(int i, long long v)
{
#ifdef NC_SKIN_TEST
    s_sk_test[i] += v;
#endif
    if (!g_sk_stats) return;
    __atomic_fetch_add(&s_sk_n[i], v, __ATOMIC_RELAXED);
    static volatile unsigned long long last;
    const unsigned long long now = __rdtsc() >> 32, was = last;
    if (!was) { __atomic_compare_exchange_n(&last, (unsigned long long*)&was, now, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED); return; }
    if (now - was < 6 || !__atomic_compare_exchange_n(&last, (unsigned long long*)&was, now, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) return;
    long long n[SK_NSTAT];
    for (int k = 0; k < SK_NSTAT; k++) n[k] = __atomic_exchange_n(&s_sk_n[k], 0, __ATOMIC_RELAXED);
    fprintf(stderr, "[native-skin] done %lld positions-only + %lld with normals (%lld groups); declined: %lld interrupt, "
            "%lld control, %lld flag, %lld repeat after blend, %lld empty, %lld range, %lld overlap, %lld long, %lld NaN%c",
            n[SK_DONE_V0], n[SK_DONE_V1], n[SK_GROUPS], n[SK_D_IRQ], n[SK_D_CTRL], n[SK_D_FLAG], n[SK_D_REPEAT],
            n[SK_D_EMPTY], n[SK_D_RANGE], n[SK_D_OVERLAP], n[SK_D_LONG], n[SK_D_NAN], 10);
}

typedef struct { uint32_t lo, hi; } sk_range;
static inline int sk_overlap(sk_range a, sk_range b) { return a.lo < b.hi && b.lo < a.hi; }

/* Walk the streams without writing: the group kinds, and every range the call reads.
 * Returns 0 (or a decline reason). */
static int sk_plan_call(const uint8_t* ls, const sk_args* A, sk_plan* pl, sk_range* rd, int* nrd,
                        uint32_t* bone_lo, uint32_t* bone_hi)
{
    uint32_t wp = A->r4, sp = A->r5, vp = A->r6, g = 0;
    int prev_rigid = 0;
    *bone_lo = 0xFFFFFFFFu; *bone_hi = 0;
    for (;; g++) {
        if (g >= 4096u) return SK_D_LONG;
        const unsigned c = ls[(A->r7 + g) & 0x3FFFFu] & 15u;
        if (c & 1u) return SK_D_CTRL;
        if (c == 8u || c == 12u || c == 14u) break;
        pl->kind[g] = (uint8_t)c;
        if (c == 6u || c == 4u) {
            for (uint32_t n = 0;; n++) {
                if (n >= 64u) return SK_D_LONG;
                const uint32_t lo = sk_hw(ls, sp);
                if (lo & 3u) return SK_D_FLAG;
                const uint32_t off = sk_hioff(ls, sp) | lo;
                for (uint32_t r = 0; r < 3; r++) {
                    const uint32_t ad = (A->r3 + 16u * r + off) & 0x3FFF0u;
                    if (ad < *bone_lo) *bone_lo = ad;
                    if (ad + 16u > *bone_hi) *bone_hi = ad + 16u;
                }
                sp += 2u;
                if (c == 4u) break;
                wp += 16u;
                if (!(lo & 4u)) break;
            }
            prev_rigid = c == 4u;
        } else if (c == 10u || c == 2u) {
            for (uint32_t n = 0;; n++) {
                if (n >= 64u) return SK_D_LONG;
                uint32_t h[4];
                for (int i = 0; i < 4; i++) h[i] = sk_hw(ls, vp + 2u * (uint32_t)i);
                if (h[3] & 3u) return SK_D_FLAG;    /* lane 3 picks the next block */
                for (int i = 0; i < 4; i++) {
                    const uint32_t off = ((h[i ^ 1] & 3u) << 16) | h[i];
                    for (uint32_t r = 0; r < 3; r++) {
                        const uint32_t ad = (A->r3 + 16u * r + off) & 0x3FFF0u;
                        if (ad < *bone_lo) *bone_lo = ad;
                        if (ad + 16u > *bone_hi) *bone_hi = ad + 16u;
                    }
                }
                vp += 8u;
                if (c == 2u) break;
                wp += 16u;
                if (!(h[3] & 4u)) break;
            }
            prev_rigid = 0;
        } else {                                    /* 0: repeat */
            if (!prev_rigid) return SK_D_REPEAT;
        }
    }
    if (!g) return SK_D_EMPTY;
    pl->groups = g;
    /* read ranges: weights, the three streams (with the shared stream's neighbour halfwords) */
    int k = 0;
    rd[k++] = (sk_range){ A->r4, wp };
    rd[k++] = (sk_range){ (A->r5 - 2u) & ~15u, (sp + 16u) & ~15u };
    rd[k++] = (sk_range){ A->r6, vp };
    rd[k++] = (sk_range){ A->r7, A->r7 + g + 1u };
    for (int i = 0; i < k; i++)
        if (rd[i].hi < rd[i].lo || rd[i].hi > SPU_LS_SIZE) return SK_D_RANGE;
    *nrd = k;
    return 0;
}

static NC_TLS sk_plan t_sk_plan;
static NC_TLS uint8_t* t_sk_save;      /* the outputs as they were, while the kernel runs */
static NC_TLS uint32_t t_sk_save_n;

/* The whole routine from its entry registers `R` (the context's own, or those saved when it was
 * armed): 1 done (outputs and frame written), 0 declined (nothing written; the reason noted). */
static int sk_call(uint8_t* ls, const u128* R, int fused, int variant)
{
    sk_args A;
    A.r1 = R[1]._u32[0]; A.r3 = R[3]._u32[0]; A.r4 = R[4]._u32[0];
    A.r5 = R[5]._u32[0]; A.r6 = R[6]._u32[0]; A.r7 = R[7]._u32[0];
    A.r8 = R[8]._u32[0]; A.r9 = R[9]._u32[0]; A.variant = variant;
    if (((A.r3 | A.r4 | A.r6 | A.r8 | A.r9 | A.r1) & 15u) || (A.r5 & 1u) ||
        A.r1 < 0x320u + 16u || A.r1 + 0x20u > SPU_LS_SIZE ||
        (A.r3 | A.r4 | A.r5 | A.r6 | A.r7 | A.r8 | A.r9) >= SPU_LS_SIZE) {
        sk_note(SK_D_RANGE, 1); return 0;
    }
    sk_plan* pl = &t_sk_plan;
    sk_range rd[8]; int nrd = 0; uint32_t blo, bhi;
    const int why = sk_plan_call(ls, &A, pl, rd, &nrd, &blo, &bhi);
    if (why) { sk_note(why, 1); return 0; }
    /* written: positions, normals, the frame (r1 - 0x320 .. r1 + 0x20) */
    const sk_range wpos = { A.r8, A.r8 + 64u * pl->groups };
    const sk_range wnrm = { A.r9, variant ? A.r9 + 64u * pl->groups : A.r9 };
    const sk_range wstk = { A.r1 - 0x320u, A.r1 + 0x20u };
    if (wpos.hi > SPU_LS_SIZE || wnrm.hi > SPU_LS_SIZE) { sk_note(SK_D_RANGE, 1); return 0; }
    rd[nrd++] = (sk_range){ blo, bhi };   /* the bones' span: conservative */
    int ov = sk_overlap(wpos, wstk) || (variant && (sk_overlap(wnrm, wstk) || sk_overlap(wnrm, wpos)));
    for (int i = 0; i < nrd && !ov; i++)
        ov = sk_overlap(rd[i], wpos) || sk_overlap(rd[i], wstk) || (variant && sk_overlap(rd[i], wnrm));
    if (ov) { sk_note(SK_D_OVERLAP, 1); return 0; }

    /* A NaN's sign and payload depend on operand order and instruction form, which the lifted
     * copy leaves to the compiler (the SPU has no NaN), and frsqest/fi read a NaN length's
     * bits: if the kernel makes one, put the outputs back and let the lifted routine run.
     * Every other result is the same in either operand order. */
    const uint32_t np = wpos.hi - wpos.lo, nn = wnrm.hi - wnrm.lo;
    if (t_sk_save_n < np + nn) {
        uint8_t* b = (uint8_t*)realloc(t_sk_save, np + nn);
        if (!b) { sk_note(SK_D_RANGE, 1); return 0; }
        t_sk_save = b; t_sk_save_n = np + nn;
    }
    memcpy(t_sk_save, ls + wpos.lo, np);
    if (nn) memcpy(t_sk_save + np, ls + wnrm.lo, nn);
    const int nan = fused ? sk_run_fused(ls, &A, pl) : sk_run_double(ls, &A, pl);
    if (nan) {
        memcpy(ls + wpos.lo, t_sk_save, np);
        if (nn) memcpy(ls + wnrm.lo, t_sk_save + np, nn);
        sk_note(SK_D_NAN, 1);
        return 0;
    }
    /* the frame the routine saves: back chain (r1), r80..r127, the link (r0) in the caller's slot */
    const uint32_t nsp = A.r1 - 0x320u;
    sk_st_q(ls, nsp, &R[1]);
    for (int r = 80; r < 128; r++) sk_st_q(ls, nsp + 0x20u + 16u * (uint32_t)(r - 80), &R[r]);
    sk_st_q(ls, nsp + 0x330u, &R[0]);
    sk_note(variant ? SK_DONE_V1 : SK_DONE_V0, 1);
    sk_note(SK_GROUPS, pl->groups);
    return 1;
}

/* ---- An interrupt pending at entry: keep its delivery where the lifted routine makes it.
 *
 * At Monza a stall-and-notify interrupt is pending at nearly every entry: the runtime holds it
 * for a few drain hops (SPU_SN_DEFER, GT5 4; Phase 19: immediate delivery froze the job ring).
 * Running the kernel then would move the handler after the whole routine. Instead the entry
 * hook arms: it saves the entry registers and a copy of everything the routine can read in its
 * first hops (the heads of the three streams, the first 12 weight quads, groups 0 and 1's
 * positions and normals, the bones of the first 12 shared entries and 12 per-vertex steps), and lets the lifted
 * routine run. Its setup and accumulation blocks write nothing but the stack frame (the same
 * quads the kernel writes); output stores are in a group's post block (0xCD30, 0xCF38, 0xD098,
 * 0xD290; positions-only 0xDBB0, 0xDCD8, 0xDD90, 0xDEA0), one group behind: the first post
 * block stores only pipeline leftovers, into group 0's slot. A jump hook at each block entry
 * (gt5p_skin_blk, gt5p_skin_post) then:
 *   - if the interrupt has been taken on this thread since arming (spu_take_interrupt: the
 *     handler ran at the lifted routine's own hop and returned here with the registers it
 *     found), nothing new is pending, at most 8 blocks and one post block have run (each block
 *     reads at most the next entry's bone and weights and the stream two entries on, the post
 *     block group 1's positions and normals: all within the copy), and the copied inputs are
 *     unchanged (group 0's slot aside, which the post block wrote: it is put back as copied),
 *     runs the kernel from the saved entry registers, restores r0, r1, r3 and r80-r127 as the
 *     routine's epilogue does, and returns through r0;
 *   - at a second post block before any take, or after 8 blocks, disarms (the lifted routine
 *     goes on);
 * and the epilogue (0xC9E0) disarms. Equivalence: the handler runs at the same point after the
 * same guest work in both; what the routine read before it is checked unchanged after it, and
 * everything else is read after it in both. GT5P_NATIVE_SKIN_RESUME=0: decline instead. */
enum { SK_SNAPQ = 256 };
typedef struct {
    const spu_context* ctx;
    int variant, fused, blocks, posts;
    unsigned takes;
    u128 regs[128];
    uint32_t nq, qa[SK_SNAPQ];
    uint8_t q[SK_SNAPQ][16];
} sk_arm_t;
static NC_TLS sk_arm_t* t_sk_arm;      /* armed state, or NULL */
static NC_TLS sk_arm_t* t_sk_arm_buf;
static int g_sk_resume = -1;
enum { SK_A_ARMED, SK_A_RESUMED, SK_A_POST, SK_A_BLOCKS, SK_A_END, SK_A_PENDING, SK_A_CHANGED, SK_A_FAILED, SK_A_N };
static volatile long long s_sk_a[SK_A_N];
#ifdef NC_SKIN_TEST
static long long s_sk_a_test[SK_A_N];
#endif
static void sk_anote(int i)
{
#ifdef NC_SKIN_TEST
    s_sk_a_test[i]++;
#endif
    if (!g_sk_stats) return;
    __atomic_fetch_add(&s_sk_a[i], 1, __ATOMIC_RELAXED);
    static volatile unsigned long long last;
    const unsigned long long now = __rdtsc() >> 32, was = last;
    if (!was) { __atomic_compare_exchange_n(&last, (unsigned long long*)&was, now, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED); return; }
    if (now - was < 6 || !__atomic_compare_exchange_n(&last, (unsigned long long*)&was, now, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) return;
    long long n[SK_A_N];
    for (int k = 0; k < SK_A_N; k++) n[k] = __atomic_exchange_n(&s_sk_a[k], 0, __ATOMIC_RELAXED);
    fprintf(stderr, "[native-skin] armed %lld (interrupt pending at entry): resumed natively after the take %lld; "
            "lifted on: %lld second post block before the take, %lld past 8 blocks, %lld epilogue, %lld new event pending, "
            "%lld inputs changed by the handler, %lld kernel declined%c",
            n[SK_A_ARMED], n[SK_A_RESUMED], n[SK_A_POST], n[SK_A_BLOCKS], n[SK_A_END], n[SK_A_PENDING],
            n[SK_A_CHANGED], n[SK_A_FAILED], 10);
}
static inline int sk_snap_add(sk_arm_t* m, const uint8_t* ls, uint32_t a)
{
    if (m->nq >= SK_SNAPQ) return 0;
    a &= 0x3FFF0u;
    m->qa[m->nq] = a;
    memcpy(m->q[m->nq], ls + a, 16);
    m->nq++;
    return 1;
}
static void sk_arm(spu_context* ctx, int fused, int variant)
{
    if (__builtin_expect(g_sk_resume < 0, 0)) { const char* e = getenv("GT5P_NATIVE_SKIN_RESUME"); g_sk_resume = !(e && e[0] == '0'); }
    if (!g_sk_resume || g_nc_irq_mode != 0) return;
    if ((ctx->event_status & ctx->event_mask) != 0x2u) return;   /* stall-and-notify only */
    if (!t_sk_arm_buf && !(t_sk_arm_buf = (sk_arm_t*)malloc(sizeof(sk_arm_t)))) return;
    sk_arm_t* m = t_sk_arm_buf;
    const uint8_t* ls = ctx->ls;
    m->ctx = ctx; m->variant = variant; m->fused = fused; m->blocks = 0; m->posts = 0; m->takes = g_spu_irq_takes; m->nq = 0;
    memcpy(m->regs, ctx->gpr, sizeof m->regs);
    const uint32_t r3 = ctx->gpr[3]._u32[0], r4 = ctx->gpr[4]._u32[0], r5 = ctx->gpr[5]._u32[0];
    const uint32_t r6 = ctx->gpr[6]._u32[0], r7 = ctx->gpr[7]._u32[0], r8 = ctx->gpr[8]._u32[0], r9 = ctx->gpr[9]._u32[0];
    int ok = 1;
    for (uint32_t k = 0; k < 2; k++) ok &= sk_snap_add(m, ls, (r7 & ~15u) + 16u * k);
    for (uint32_t k = 0; k < 4; k++) ok &= sk_snap_add(m, ls, ((r5 - 2u) & ~15u) + 16u * k);
    for (uint32_t k = 0; k < 7; k++) ok &= sk_snap_add(m, ls, (r6 & ~15u) + 16u * k);
    for (uint32_t k = 0; k < 12; k++) ok &= sk_snap_add(m, ls, r4 + 16u * k);
    for (uint32_t k = 0; k < 8; k++) ok &= sk_snap_add(m, ls, r8 + 16u * k);         /* groups 0 and 1 */
    if (variant) for (uint32_t k = 0; k < 8; k++) ok &= sk_snap_add(m, ls, r9 + 16u * k);
    for (uint32_t k = 0; k < 12; k++) {
        const uint32_t p = r5 + 2u * k, off = sk_hioff(ls, p) | sk_hw(ls, p);
        for (uint32_t r = 0; r < 3; r++) ok &= sk_snap_add(m, ls, r3 + 16u * r + off);
    }
    for (uint32_t k = 0; k < 12; k++) {
        uint32_t h[4];
        for (int i = 0; i < 4; i++) h[i] = sk_hw(ls, r6 + 8u * k + 2u * (uint32_t)i);
        for (int i = 0; i < 4; i++) {
            const uint32_t off = ((h[i ^ 1] & 3u) << 16) | h[i];
            for (uint32_t r = 0; r < 3; r++) ok &= sk_snap_add(m, ls, r3 + 16u * r + off);
        }
    }
    if (!ok) return;
    t_sk_arm = m;
    sk_anote(SK_A_ARMED);
}
/* a block of the armed routine is about to run */
static int sk_block(spu_context* ctx, int post)
{
    sk_arm_t* m = t_sk_arm;
    if (m->ctx != ctx) return 0;
    m->blocks++;
    if (g_spu_irq_takes == m->takes) {
        /* the first post block may run before the take: it stores only the pipeline's
         * leftovers into group 0's slot (its real values come with the second) */
        if (post && ++m->posts > 1) { t_sk_arm = NULL; sk_anote(SK_A_POST); }
        else if (m->blocks >= 8) { t_sk_arm = NULL; sk_anote(SK_A_BLOCKS); }
        return 0;
    }
    t_sk_arm = NULL;
    if (m->blocks > 8) { sk_anote(SK_A_BLOCKS); return 0; }
    if (ctx->int_enable && (ctx->event_status & ctx->event_mask)) { sk_anote(SK_A_PENDING); return 0; }
    const uint32_t p0 = m->regs[8]._u32[0], n0 = m->regs[9]._u32[0];
    #define SK_SLOT0(a) (m->posts && (((a) - p0 < 64u) || (m->variant && (a) - n0 < 64u)))
    for (uint32_t k = 0; k < m->nq; k++)
        if (!SK_SLOT0(m->qa[k]) && memcmp(m->q[k], ctx->ls + m->qa[k], 16)) { sk_anote(SK_A_CHANGED); return 0; }
    /* group 0's slot as the routine read it (the leftovers stored there are overwritten anyway) */
    uint8_t keep[8][16]; uint32_t keep_a[8], nk = 0;
    for (uint32_t k = 0; k < m->nq; k++)
        if (SK_SLOT0(m->qa[k]) && nk < 8) {
            keep_a[nk] = m->qa[k]; memcpy(keep[nk], ctx->ls + m->qa[k], 16); nk++;
            memcpy(ctx->ls + m->qa[k], m->q[k], 16);
        }
    #undef SK_SLOT0
    if (!sk_call(ctx->ls, m->regs, m->fused, m->variant)) {
        for (uint32_t k = 0; k < nk; k++) memcpy(ctx->ls + keep_a[k], keep[k], 16);
        sk_anote(SK_A_FAILED); return 0;
    }
    /* the registers the epilogue restores (r3 is never written) */
    ctx->gpr[0] = m->regs[0]; ctx->gpr[1] = m->regs[1]; ctx->gpr[3] = m->regs[3];
    memcpy(&ctx->gpr[80], &m->regs[80], 48 * sizeof(u128));
    sk_anote(SK_A_RESUMED);
    return 1;
}

static int sk_hook(spu_context* ctx, int fused, int variant, uint32_t entry)
{
    int on = g_sk_on;
    if (__builtin_expect(on < 0, 0)) on = sk_init();
    t_sk_arm = NULL;
    if (!on) return 0;
    {
        const int gate = nc_irq_gate(ctx, entry);
        if (gate) {
            if (gate > 0) { sk_note(SK_D_IRQ, 1); sk_arm(ctx, fused, variant); }
            return gate < 0 ? -1 : 0;
        }
    }
    return sk_call(ctx->ls, ctx->gpr, fused, variant);
}

int gt5p_skin_c740(spu_context* ctx, int fused) { return sk_hook(ctx, fused, 0, 0xC740u); }
int gt5p_skin_c760(spu_context* ctx, int fused) { return sk_hook(ctx, fused, 1, 0xC760u); }
/* jump hooks ("RET") at the routine's accumulation and post blocks; a plain hook at its epilogue */
int gt5p_skin_blk(spu_context* ctx, int fused) { (void)fused; return __builtin_expect(t_sk_arm != NULL, 0) ? sk_block(ctx, 0) : 0; }
int gt5p_skin_post(spu_context* ctx, int fused) { (void)fused; return __builtin_expect(t_sk_arm != NULL, 0) ? sk_block(ctx, 1) : 0; }
void gt5p_skin_end(spu_context* ctx)
{
    (void)ctx;
    if (t_sk_arm) { t_sk_arm = NULL; sk_anote(SK_A_END); }
}
