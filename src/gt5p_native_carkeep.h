/* GT5P_CAR_KEEP: car parts kept finished between pictures (part of gt5p_native_w4_vm.c; docs/plan-kept-cars.md).
 *
 * The method, the reading of the job's input and the tests of a part's box are after gt5-recomp's native_carkeep.h
 * (MIT, third_party_notices/gt5-recomp-LICENSE.txt).
 *
 * A W4 job makes the same vertices again whenever the same part comes with the same pose. The camera and the car's place only
 * decide which triangles are left out. So a part that comes again in a later picture can be drawn from what an earlier job made.
 *
 * GT5P_CAR_KEEP unset: 1 on a PC with more than 12 GB of memory, else 0.
 * GT5P_CAR_KEEP=0: off.
 * GT5P_CAR_KEEP=1: a part that comes again is drawn from the memory (gt5p_native_carstore.h) and its job is not done. The first time it comes
 *   again its job runs and leaves its vertices and all its triangles there. The part's box decides: off the screen or behind an
 *   occluder: a draw of nothing; between the near and the far plane: the kept draw; across a plane: the job as always.
 *   3: follows GT5P_AB.
 * GT5P_CAR_KEEP=2: compare only. Every job runs as always. What a kept part would have drawn is held against what the job made:
 *   - the vertices, their layout and the list of triangles before any is left out: byte for byte;
 *   - every triangle the job leaves over is one of the kept ones, in the same order;
 *   - where the part's box says "draw nothing", the job has no triangle left;
 *   - the facing rule the graphics card would get drops no triangle that the job leaves over.
 * Nothing of it is drawn, and the game sees no difference. Every 5 s "[car-keep] ..".
 */
#include <math.h>
#include <windows.h>
#include "../../libs/video/rsx_kept.h"      /* beside the include path runtime/spu */
extern uint8_t* vm_base;

enum { CK_OFF = 0, CK_ON = 1, CK_COMPARE = 2, CK_AB = 3 };
enum { CKR_NONE, CKR_MAKE, CKR_CHECK, CKR_DRAW };
enum { CK_BOX_MIXED, CK_BOX_INSIDE, CK_BOX_NOTHING };
#define CK_SETS   16384u                /* of 4 */
#define CK_SEEN   65536u
#define CK_AGAIN  2u                    /* pictures between two sightings before a part counts as coming again */
#define CK_TRIS   8192u

typedef struct {
    uint64_t k0, k1;                    /* k1 0: empty */
    uint32_t at, page;                  /* in the kept memory: the vertices, then (ck_tris) the triangles, three BE halfwords each */
    long gen;
    uint32_t vlen, ntri, stride, rows, used;
    uint32_t nattr, attr[16];           /* place in the job's attribute names << 8 | offset in a vertex, in the order they are written */
    float lo[3], hi[3];
    uint8_t blind;                      /* its program has no camera */
} CkPart;
static inline uint32_t ck_tris(const CkPart* e) { return e->at + ((e->vlen + 127u) & ~127u); }
static inline uint8_t* ck_mem(uint32_t at) { return vm_base + RSX_KEPT_EA + at; }

/* the job's input: what stands where */
typedef struct {
    uint32_t in, end, arg[45], prog, prog_len, nmat, mat0, room;     /* room: bytes for its draw's commands */
    int blind;
} CkJob;

/* a job on its way through the program */
typedef struct {
    int state, packs, lists;
    CkPart part;
    CkJob job;
    uint32_t tris, slot, box, quads;    /* quads: occluders. Noted at the start: after op 0x1F the input belongs to the next job */
    float m[16], vp[4], sc[4];
    int flip, two_sided, camera;
} CkRun;

enum { CKS_JOBS, CKS_OTHER, CKS_FIRST, CKS_PASS, CKS_MAKE, CKS_FULL, CKS_UNFIT, CKS_SAME, CKS_DIFF, CKS_LIST, CKS_NOTHING, CKS_NOTHING_BAD, CKS_MIXED,
       CKS_INSIDE, CKS_QUADS, CKS_TWO, CKS_FRONT, CKS_BACK, CKS_LOST, CKS_LOST_BIG, CKS_CYC, CKS_CYC_AGAIN, CKS_DRAWN, CKS_EMPTY, CKS_TRIS, CKS_GONE, CKS_TIGHT, CKS_CYC_DRAWN, CKS_N };
static volatile long long s_ck[CKS_N];
#define CK_ADD(k, n) _InterlockedExchangeAdd64(&s_ck[k], (long long)(n))
static CkPart* s_ck_part;
static volatile uint64_t* s_ck_seen;
static volatile long s_ck_lock[64], s_ck_said;
static _Thread_local uint16_t* t_ck_list;
extern volatile int g_ps3_ab;           /* spu_coherency.c */

static inline void ck_lock(volatile long* l)
{
    for (uint32_t n = 0; _InterlockedExchange(l, 1); ) while (*l) { if (++n & 255u) _mm_pause(); else SwitchToThread(); }
}
static inline void ck_unlock(volatile long* l) { _InterlockedExchange(l, 0); }
#include "gt5p_native_carstore.h"

static int ck_mode(void)
{
    static volatile int mode = -1;
    static volatile long once;
    if (__builtin_expect(mode >= 0, 1)) return mode;
    if (_InterlockedExchange(&once, 1)) { while (mode < 0) _mm_pause(); return mode; }
    const char* e = getenv("GT5P_CAR_KEEP");
    int m = !(e && *e) ? cs_much_memory() : atoi(e) >= CK_ON && atoi(e) <= CK_AB ? atoi(e) : CK_OFF;
    if (m) {
        s_ck_part = (CkPart*)calloc(CK_SETS * 4u, sizeof *s_ck_part);
        s_ck_seen = (volatile uint64_t*)calloc(CK_SEEN, sizeof *s_ck_seen);
        if (!s_ck_part || !s_ck_seen || !cs_init()) m = CK_OFF;
        fprintf(stderr, "[car-keep] %s, up to %u MB\n", !m ? "no memory, off" : m == CK_COMPARE ? "compare only: every car part is made as always" : "finished car parts are kept between pictures", s_cs_most >> 8);
        fflush(stderr);
    }
    mode = m;
    return m;
}

static inline float ck_f(const uint8_t* ls, uint32_t a) { const uint32_t u = w4_rd32(ls, a); float f; memcpy(&f, &u, 4); return f; }

/* ---- the key: 128 bits. Four lanes, one AES round for each 16 bytes, mixed at the end.
 * Uses SSE4.1 + AES-NI (never AVX2: Sandy/Ivy Bridge CPUs like i5-2500 lack AVX2, issue #136)
 * with a portable 64-bit fallback when CPUID lacks AES-NI or GT5P_CAR_KEEP_AES=0. */
typedef struct {
    union { __m128i s[4]; uint64_t u[4]; };
    uint64_t len;
    int aes;
} CkHash;
#define CK_AES __attribute__((target("sse4.1,aes"), noinline))
static int s_ck_aes;
static __attribute__((noinline)) int ck_check_aes(void)
{
    const char* e = getenv("GT5P_CAR_KEEP_AES");
    int ok = 0;
    if (!(e && e[0] == '0')) {
        int r[4];
        __cpuid(r, 0);
        if (r[0] >= 1) {
            __cpuidex(r, 1, 0);
            /* ECX bit 19 = SSE4.1, bit 25 = AES-NI */
            ok = ((r[2] & ((1 << 19) | (1 << 25))) == ((1 << 19) | (1 << 25)));
        }
    }
    __atomic_store_n(&s_ck_aes, ok ? 1 : -1, __ATOMIC_RELAXED);
    return ok;
}
static inline int ck_use_aes(void)
{
    int m = __atomic_load_n(&s_ck_aes, __ATOMIC_RELAXED);
    return m ? m > 0 : ck_check_aes();
}
static inline uint64_t ck_mix64(uint64_t x)
{
    x ^= x >> 30; x *= 0xBF58476D1CE4E5B9ull;
    x ^= x >> 27; x *= 0x94D049BB133111EBull;
    return x ^ (x >> 31);
}
static CK_AES void ck_hash_aes_start(CkHash* h)
{
    for (int i = 0; i < 4; i++) h->s[i] = _mm_set_epi64x((long long)(0x9E3779B97F4A7C15ull * (uint64_t)(2 * i + 1)), (long long)(0xC2B2AE3D27D4EB4Full ^ (uint64_t)i << 32));
}
static CK_AES void ck_hash_aes(CkHash* h, const uint8_t* p, uint32_t n)
{
    const __m128i k = _mm_set_epi64x((long long)0xE7037ED1A0B428DBull, (long long)0x8EBC6AF09C88C6E3ull);
    __m128i a = h->s[0], b = h->s[1], c = h->s[2], d = h->s[3];
    for (; n >= 64u; n -= 64u, p += 64) {
        a = _mm_aesenc_si128(_mm_xor_si128(a, _mm_loadu_si128((const __m128i*)p)), k);
        b = _mm_aesenc_si128(_mm_xor_si128(b, _mm_loadu_si128((const __m128i*)(p + 16))), k);
        c = _mm_aesenc_si128(_mm_xor_si128(c, _mm_loadu_si128((const __m128i*)(p + 32))), k);
        d = _mm_aesenc_si128(_mm_xor_si128(d, _mm_loadu_si128((const __m128i*)(p + 48))), k);
    }
    for (; n; ) {
        const uint32_t m = n < 16u ? n : 16u;
        uint8_t t[16] = { 0 };
        memcpy(t, p, m); p += m; n -= m;
        const __m128i x = _mm_aesenc_si128(_mm_xor_si128(a, _mm_loadu_si128((const __m128i*)t)), k);
        a = b; b = c; c = d; d = x;
    }
    h->s[0] = a; h->s[1] = b; h->s[2] = c; h->s[3] = d;
}
static CK_AES void ck_hash_aes_end(const CkHash* h, uint64_t* k0, uint64_t* k1)
{
    __m128i x = _mm_xor_si128(h->s[0], _mm_set_epi64x((long long)h->len, (long long)~h->len));
    for (int i = 1; i < 4; i++) x = _mm_aesenc_si128(_mm_aesenc_si128(x, h->s[i]), h->s[i]);
    for (int i = 0; i < 3; i++) x = _mm_aesenc_si128(x, h->s[0]);
    *k0 = (uint64_t)_mm_cvtsi128_si64(x); *k1 = (uint64_t)_mm_extract_epi64(x, 1) | 1u;
}
static void ck_hash_sw_start(CkHash* h)
{
    for (int i = 0; i < 4; i++) h->u[i] = 0x9E3779B97F4A7C15ull * (uint64_t)(2 * i + 1) ^ (0xC2B2AE3D27D4EB4Full + ((uint64_t)i << 32));
}
static void ck_hash_sw(CkHash* h, const uint8_t* p, uint32_t n)
{
    uint64_t a = h->u[0], b = h->u[1], c = h->u[2], d = h->u[3];
    for (; n >= 32u; n -= 32u, p += 32) {
        uint64_t w0, w1, w2, w3;
        memcpy(&w0, p, 8); memcpy(&w1, p + 8, 8); memcpy(&w2, p + 16, 8); memcpy(&w3, p + 24, 8);
        a = ck_mix64(a ^ w0); b = ck_mix64(b ^ w1); c = ck_mix64(c ^ w2); d = ck_mix64(d ^ w3);
    }
    for (; n; ) {
        const uint32_t m = n < 8u ? n : 8u;
        uint64_t w = 0;
        memcpy(&w, p, m); p += m; n -= m;
        const uint64_t x = ck_mix64(a ^ w);
        a = b; b = c; c = d; d = x;
    }
    h->u[0] = a; h->u[1] = b; h->u[2] = c; h->u[3] = d;
}
static void ck_hash_sw_end(const CkHash* h, uint64_t* k0, uint64_t* k1)
{
    uint64_t x = ck_mix64(h->u[0] ^ h->len ^ ck_mix64(h->u[2] + 0x9E3779B97F4A7C15ull));
    uint64_t y = ck_mix64(h->u[1] ^ ~h->len ^ ck_mix64(h->u[3] + 0xBF58476D1CE4E5B9ull));
    *k0 = ck_mix64(x ^ (y >> 17) ^ (y << 47));
    *k1 = ck_mix64(y ^ (x >> 23) ^ (x << 41)) | 1u;
}
static inline void ck_hash_start(CkHash* h)
{
    h->len = 0;
    h->aes = ck_use_aes();
    if (h->aes) ck_hash_aes_start(h); else ck_hash_sw_start(h);
}
static inline void ck_hash(CkHash* h, const uint8_t* p, uint32_t n)
{
    h->len = h->len * 0x100000001B3ull + n;                      /* where one piece ends and the next begins counts too */
    if (h->aes) ck_hash_aes(h, p, n); else ck_hash_sw(h, p, n);
}
static inline void ck_hash_end(const CkHash* h, uint64_t* k0, uint64_t* k1)
{
    if (h->aes) ck_hash_aes_end(h, k0, k1); else ck_hash_sw_end(h, k0, k1);
}

/* ---- the job's input. 0: not a shape this file reads, the job is left alone */
static int ck_read(const uint8_t* ls, uint32_t w, CkJob* j)
{
    const uint64_t view = 1ull << 0x0E | 1ull << 0x25, views = view | 1ull << 0x0F | 1ull << 0x2B | 1ull << 0x2C;
    const uint64_t need = 1ull | 1ull << 0x04 | 1ull << 0x07 | 1ull << 0x13 | 1ull << 0x1F | 1ull << 0x27 | 1ull << 0x2A;
    const uint32_t in = w4_rd32(ls, w + 0x90u), p = w4_rd32(ls, w + 0x1C0u);
    if ((in & 15u) || in < 0x11900u || in + 0x8000u > w || (p & 1u) || p + 0x140u > SPU_LS_SIZE) return 0;
    memset(j, 0, sizeof *j);
    uint64_t have = 0;
    uint32_t at = p + 2u;
    for (uint32_t n = 0;; n++) {
        const uint32_t op = ls[at];
        if (op >= 45u || n > 24u || !k_w4_op_hw[op] || !(k_w4_monza_mask >> op & 1u) || (have >> op & 1u)) return 0;
        have |= 1ull << op;
        j->arg[op] = w4_rd16(ls, at + 2u);
        if (op == 0x19u) j->nmat = w4_rd16(ls, at + 4u);
        at += 2u * k_w4_op_hw[op];
        if (!op) break;
    }
    if ((have & need) != need) return 0;
    j->blind = (have & view) != view;
    if (j->blind && (have & views)) return 0;
    if (!(have & 1ull << 0x2C) != !(have & 1ull << 0x2B)) return 0;
    j->in = in; j->prog = p + 2u; j->prog_len = at - (p + 2u);
    /* what belongs to the picture lies in front of the part's data */
    const uint32_t d = j->arg[7];
    if ((d & 15u) || d < 0x100u || d >= 0x8000u) return 0;
    static const uint8_t front[5] = { 0x04, 0x0E, 0x0F, 0x13, 0x2B }, rows[5] = { 9, 7, 4, 1, 1 };
    for (int i = 0; i < 5; i++) {
        const uint32_t a = j->arg[front[i]];
        if (a && ((a & 15u) || a + 16u * (!i && j->blind ? 3u : rows[i]) > d)) return 0;
    }
    if (j->arg[0x2B]) { const uint32_t n = w4_rd32(ls, in + j->arg[0x2B]); if (n > 31u || j->arg[0x2B] + 16u + 64u * n > d) return 0; }
    static const uint8_t behind[7] = { 0x08, 0x09, 0x0A, 0x0C, 0x14, 0x18, 0x19 };
    for (int i = 0; i < 7; i++) if (j->arg[behind[i]] && j->arg[behind[i]] < d) return 0;
    /* The list the input was gathered by ends with the 32 KB buffer. Its start is the last entry that can be one: the 256 bytes of
     * the program, followed by 48 bytes that lie inside of them in main memory. */
    const uint32_t top = in + 0x8000u;
    uint32_t q = top - 16u, cur = 0;
    if (j->arg[4] != 0x100u) return 0;
    for (;; q -= 8u) {
        if (q < top - 0x400u) return 0;
        if ((w4_rd32(ls, q) & 0x7FFFu) == 0x100u && (w4_rd32(ls, q + 8u) & 0x7FFFu) == 0x30u && w4_rd32(ls, q + 12u) - w4_rd32(ls, q + 4u) < 0x100u) break;
    }
    const uint32_t m = j->arg[0x19];
    int whole = 0;
    for (; q < top; q += 8u) {
        const uint32_t s = w4_rd32(ls, q) & 0x7FFFu;
        if (s & 15u) return 0;
        whole |= cur == d;
        if (m && !j->mat0 && s && cur < m + 48u * j->nmat && cur + s > m) j->mat0 = cur;     /* the piece the matrices begin in */
        cur += s;
    }
    if (!whole || cur <= d || cur > 0x7C00u || m + 48u * j->nmat > cur) return 0;
    if (m && (j->mat0 < d || j->mat0 > m || (m & 15u))) return 0;
    j->end = in + cur;
    j->room = w4_rd32(ls, in + 0x124u);
    return w4_rd32(ls, in + 0x118u) == 0u;                       /* else: drawn only if a report says so */
}

static void ck_key(const uint8_t* ls, uint32_t w, const CkJob* j, uint64_t* k0, uint64_t* k1)
{
    CkHash h;
    ck_hash_start(&h);
    ck_hash(&h, ls + j->prog, j->prog_len);
    ck_hash(&h, ls + j->in + j->arg[4], 16u);                    /* the names of the attributes */
    ck_hash(&h, ls + j->in + j->arg[0x13], 16u);                 /* the blend */
    ck_hash(&h, ls + w + 0x94u, 8u);
    uint32_t from = j->in + j->arg[7];
    if (j->arg[0x19]) {                                          /* not what other parts have in front of the first matrix */
        ck_hash(&h, ls + from, j->in + j->mat0 - from);
        from = j->in + j->arg[0x19];
    }
    ck_hash(&h, ls + from, j->end - from);
    ck_hash_end(&h, k0, k1);
}

/* ---- the camera */
static int ck_camera(const uint8_t* ls, CkRun* r)
{
    const uint32_t v = r->job.in + r->job.arg[0x0E], b = r->job.arg[0x0F] ? r->job.in + r->job.arg[0x0F] : 0u;
    r->flip = (int8_t)ls[v + 1u] > 0; r->two_sided = (int8_t)ls[v + 2u] > 0;
    for (int i = 0; i < 4; i++) for (int k = 0; k < 4; k++) {
        double s = b ? 0.0 : ck_f(ls, v + 16u + 16u * i + 4u * k);
        if (b) for (int n = 0; n < 4; n++) s += (double)ck_f(ls, v + 16u + 16u * i + 4u * n) * ck_f(ls, b + 16u * n + 4u * k);
        r->m[4 * i + k] = (float)s;
        if (!isfinite(r->m[4 * i + k])) return 0;
    }
    for (int i = 0; i < 4; i++) { r->vp[i] = ck_f(ls, v + 0x50u + 4u * i); r->sc[i] = (float)w4_rd16(ls, v + 8u + 2u * i); if (!isfinite(r->vp[i])) return 0; }
    r->sc[1] -= r->sc[0]; r->sc[3] -= r->sc[2];                  /* left, right, top, bottom: the right and bottom as widths, as the job has them */
    return 1;
}
static inline void ck_clip(const float* m, const double* p, double* q)
{
    for (int i = 0; i < 4; i++) q[i] = m[4 * i] * p[0] + m[4 * i + 1] * p[1] + m[4 * i + 2] * p[2] + m[4 * i + 3];
}
static inline void ck_corner(const CkPart* e, int k, double* p) { for (int i = 0; i < 3; i++) p[i] = (k >> i & 1) ? e->hi[i] : e->lo[i]; }

/* The box in clip space. The tests are linear, so what holds for the corners holds for all of it. */
static int ck_box(const CkRun* r, const CkPart* e)
{
    int off[4] = { 1, 1, 1, 1 }, near_ = 1, far_ = 1, in = 1;
    for (int k = 0; k < 8; k++) {
        double p[3], q[4];
        ck_corner(e, k, p); ck_clip(r->m, p, q);
        const double sx = r->vp[0] * q[0] + (r->vp[1] - r->sc[0]) * q[3], sy = r->vp[2] * q[1] + (r->vp[3] - r->sc[2]) * q[3];
        if (!(sx < -4.0 * q[3])) off[0] = 0;
        if (!(sx > (r->sc[1] + 4.0) * q[3])) off[1] = 0;
        if (!(sy < -4.0 * q[3])) off[2] = 0;
        if (!(sy > (r->sc[3] + 4.0) * q[3])) off[3] = 0;
        if (!(q[2] < -q[3] * 1.001 - 1e-4)) near_ = 0;
        if (!(q[2] > q[3] * 1.001 + 1e-4)) far_ = 0;
        if (!(q[3] > 1e-4) || !(q[3] - q[2] > q[3] * 1e-5 + 1e-6) || !(q[2] >= -q[3] * 0.999)) in = 0;
    }
    if (near_ || far_ || (in && (off[0] | off[1] | off[2] | off[3]))) return CK_BOX_NOTHING;
    return in ? CK_BOX_INSIDE : CK_BOX_MIXED;
}

/* 1: the box (between the planes) lies wholly behind one of the occluder quads. The margins are far above what the job's floats lose. */
static int ck_behind(const uint8_t* ls, const CkRun* r, const CkPart* e)
{
    if (!r->job.arg[0x2B]) return 0;
    const uint32_t at0 = r->job.in + r->job.arg[0x2B], n = w4_rd32(ls, at0), v = r->job.in + r->job.arg[0x0E];
    double b[8][3];
    float world[16];
    for (int k = 0; k < 8; k++) {
        double p[3], q[4];
        ck_corner(e, k, p); ck_clip(r->m, p, q);
        if (!(q[3] > 1e-4)) return 0;
        for (int i = 0; i < 3; i++) b[k][i] = q[i] / q[3];
    }
    for (int i = 0; i < 16; i++) world[i] = ck_f(ls, v + 16u + 4u * i);
    for (uint32_t c = 0; c < n; c++) {
        double q[4][3];
        int bad = 0;
        for (int k = 0; k < 4 && !bad; k++) {
            double p[3], t[4];
            for (int i = 0; i < 3; i++) p[i] = ck_f(ls, at0 + 16u + 64u * c + 16u * k + 4u * i);
            ck_clip(world, p, t);
            if (!(t[3] > 1e-3)) bad = 1;
            else for (int i = 0; i < 3; i++) q[k][i] = t[i] / t[3];
        }
        if (bad) continue;
        const double area = (q[2][0] - q[0][0]) * (q[3][1] - q[1][1]) - (q[3][0] - q[1][0]) * (q[2][1] - q[0][1]), side = area < 0.0 ? -1.0 : 1.0;
        const double ax = q[1][0] - q[0][0], ay = q[1][1] - q[0][1], az = q[1][2] - q[0][2], cx = q[2][0] - q[1][0], cy = q[2][1] - q[1][1], cz = q[2][2] - q[1][2];
        const double nz = ax * cy - ay * cx;
        if (!(fabs(area) > 1e-9) || !(fabs(nz) > 1e-10)) continue;
        const double gx = -(ay * cz - az * cy) / nz, gy = -(az * cx - ax * cz) / nz;
        int in = 1;
        for (int k = 0; k < 8 && in; k++) {
            for (int s = 0; s < 4; s++) {
                const double *A = q[s], *B = q[(s + 1) & 3], ex = B[0] - A[0], ey = B[1] - A[1];
                if (!(side * (ex * (b[k][1] - A[1]) - ey * (b[k][0] - A[0])) > 1e-5 * sqrt(ex * ex + ey * ey))) in = 0;
            }
            if (!(b[k][2] - (q[0][2] + gx * (b[k][0] - q[0][0]) + gy * (b[k][1] - q[0][1])) > 1e-6) || !(b[k][2] >= 0.0)) in = 0;
        }
        if (in) return 1;
    }
    return 0;
}

/* ---- the table */
static CkPart* ck_set(uint64_t k0) { return s_ck_part + 4u * ((uint32_t)(k0 >> 20) & (CK_SETS - 1u)); }
static volatile long* ck_set_lock(uint64_t k0) { return &s_ck_lock[(uint32_t)(k0 >> 20) & 63u]; }
static int ck_find(uint64_t k0, uint64_t k1, CkPart* out)
{
    CkPart* s = ck_set(k0);
    int hit = 0;
    ck_lock(ck_set_lock(k0));
    for (int i = 0; i < 4 && !hit; i++) if (s[i].k0 == k0 && s[i].k1 == k1) { s[i].used = g_rsx_kept_pictures; *out = s[i]; hit = 1; }
    ck_unlock(ck_set_lock(k0));
    return hit;
}
/* in the place of the same part, an empty one, or the one nobody drew for longest (its memory goes back by age) */
static void ck_put(const CkPart* n)
{
    CkPart *s = ck_set(n->k0), *to = s;
    ck_lock(ck_set_lock(n->k0));
    for (int i = 0; i < 4; i++) {
        if (!s[i].k1 || (s[i].k0 == n->k0 && s[i].k1 == n->k1)) { to = &s[i]; break; }
        if ((int32_t)(s[i].used - to->used) < 0) to = &s[i];
    }
    *to = *n;
    ck_unlock(ck_set_lock(n->k0));
}
static void ck_drop(uint64_t k0, uint64_t k1, long gen)
{
    CkPart* s = ck_set(k0);
    ck_lock(ck_set_lock(k0));
    for (int i = 0; i < 4; i++) if (s[i].k0 == k0 && s[i].k1 == k1 && s[i].gen == gen) s[i].k1 = 0;
    ck_unlock(ck_set_lock(k0));
}

static void ck_say(void)
{
    static volatile long lock;
    static unsigned long long next;
    static long long was[CKS_N];
    static uint32_t was_p;
    static long long was_given;
    const unsigned long long ms = GetTickCount64();
    if (ms < next || _InterlockedExchange(&lock, 1)) return;
    if (ms >= next) {
        long long d[CKS_N];
        const uint32_t p = g_rsx_kept_pictures;
        for (int i = 0; i < CKS_N; i++) { const long long v = s_ck[i]; d[i] = v - was[i]; was[i] = v; }
        const double n = p != was_p ? p - was_p : 1;
        if (next && d[CKS_JOBS]) {
            const long long hits = d[CKS_INSIDE] + d[CKS_NOTHING] + d[CKS_NOTHING_BAD] + d[CKS_MIXED];
            fprintf(stderr, "[car-keep] a picture: %.0f parts; drawn from the memory %.0f (%.0f triangles), nothing to draw %.0f, across a plane %.0f, first seen %.0f, again in the same picture %.0f, "
                    "kept now %.0f, unfit %.0f, not read %.0f, no room %.0f, given away %.0f, commands too long %.0f | %u of %u MB, %.0f parts a picture given away | two-sided %.0f, behind an occluder %.0f\n",
                    d[CKS_JOBS] / n, d[CKS_DRAWN] / n, d[CKS_TRIS] / n, d[CKS_EMPTY] / n, d[CKS_MIXED] / n, d[CKS_FIRST] / n, d[CKS_PASS] / n, d[CKS_MAKE] / n, d[CKS_UNFIT] / n, d[CKS_OTHER] / n,
                    d[CKS_FULL] / n, d[CKS_GONE] / n, d[CKS_TIGHT] / n, s_cs_open >> 8, s_cs_most >> 8, (double)(s_cs_given - was_given) / n, d[CKS_TWO] / n, d[CKS_QUADS] / n);
            if (d[CKS_DRAWN] + d[CKS_EMPTY])
                fprintf(stderr, "[car-keep]   a drawn part takes %.0f cycles, a made one %.0f | kept draws so far: the game's own culling %llu, set for the draw %llu, nothing to see %llu, two-sided %llu\n",
                        (double)d[CKS_CYC_DRAWN] / (double)(d[CKS_DRAWN] + d[CKS_EMPTY]), (double)d[CKS_CYC] / (double)(d[CKS_JOBS] - d[CKS_DRAWN] - d[CKS_EMPTY]),
                        g_rsx_kept_draws[0], g_rsx_kept_draws[1], g_rsx_kept_draws[2], g_rsx_kept_draws[3]);
            if (hits)
                fprintf(stderr, "[car-keep]   compared so far: the same %lld, DIFFERENT %lld (triangles %lld) | \"nothing\" right %lld, WRONG %lld | triangles left by the job: facing %lld, AWAY %lld | "
                        "left out by it though facing, on the screen and over a pixel wide: %lld, over 4 pixels wide: %lld | time of the parts that come again %.1f%% of all\n",
                        s_ck[CKS_SAME], s_ck[CKS_DIFF], s_ck[CKS_LIST], s_ck[CKS_NOTHING], s_ck[CKS_NOTHING_BAD], s_ck[CKS_FRONT], s_ck[CKS_BACK], s_ck[CKS_LOST], s_ck[CKS_LOST_BIG],
                        d[CKS_CYC] ? 100.0 * (double)d[CKS_CYC_AGAIN] / (double)d[CKS_CYC] : 0.0);
        }
        was_given = s_cs_given;
        fflush(stderr);
        was_p = p;
        next = ms + 5000u;
    }
    _InterlockedExchange(&lock, 0);
}

/* ---- the job */
/* words of a kept part's draw: the vertex cache note, the attributes, the list's place, begin, the list, end, and the list's format as it was */
static inline uint32_t ck_words(const CkPart* e) { return 2u + 2u * e->nattr + 4u + 2u + 1u + (3u * e->ntri + 255u) / 256u + 2u + 2u; }

/* After op 0x04. The draw, or one of nothing, goes where the job's own would go, and the input buffer goes back (op 0x1F): without that the lanes stop. */
static __attribute__((noinline)) int ck_draw(spu_context* ctx, uint32_t w, CkRun* r)
{
    uint8_t* ls = ctx->ls;
    const CkPart* e = &r->part;
    const uint32_t jd = r->job.in + r->job.arg[4], slot = w4_rd32(ls, jd + 0x20u), size = w4_rd32(ls, jd + 0x24u), sem = w4_rd32(ls, jd + 0x28u);
    const uint32_t at = r->job.in + 0x400u;                      /* inside the job's input, which nobody reads any more */
    if (w4_rd32(ls, w + 0x420u) || !slot || (slot & 15u) || !size || size > 0x1000u || (size & 15u)) return 0;
    uint8_t names[16];
    memcpy(names, ls + jd, 16);
    const uint32_t tag = ls[(w + (w4_rd32(ls, w + 0xC0u) & 0x3Cu) + 0xC4u) & 0x3FFFFu] & 31u;
    memset(ls + at, 0, size + 16u);
    const int show = r->box == CK_BOX_INSIDE;
    if (show) {
        const uint32_t n = 3u * e->ntri, nw = (n + 255u) / 256u;
        const uint32_t rule = r->job.blind ? 1u : (uint32_t)r->two_sided | (uint32_t)r->flip << 1 | (uint32_t)(r->vp[0] < 0.0f) << 2 | (uint32_t)(r->vp[2] < 0.0f) << 3;
        uint32_t p = at;
        if (sem) { w4_wr32(ls, p, 0x00041710u); p += 8u; }
        for (uint32_t i = 0; i < e->nattr; i++) for (uint32_t k = 0; k < 16u; k++) if (names[k] == (uint8_t)(e->attr[i] >> 8)) {
            w4_wr32(ls, p, 0x00041680u + 4u * k); w4_wr32(ls, p + 4u, (0x80000000u | (RSX_KEPT_IO + e->at)) + (e->attr[i] & 0xFFu)); p += 8u;
            break;
        }
        w4_wr32(ls, p, 0x0004181Cu); w4_wr32(ls, p + 4u, RSX_KEPT_IO + ck_tris(e));
        w4_wr32(ls, p + 8u, 0x00041820u); w4_wr32(ls, p + 12u, 0x11u | RSX_KEPT_FACING(rule));
        w4_wr32(ls, p + 16u, 0x00041808u); w4_wr32(ls, p + 20u, 5u); w4_wr32(ls, p + 24u, 0x40001824u | nw << 18); p += 28u;
        for (uint32_t i = 0; i < nw; i++, p += 4u) w4_wr32(ls, p, (i + 1u < nw ? 255u : (n - 1u) & 255u) << 24 | i << 8);
        w4_wr32(ls, p, 0x00041808u); w4_wr32(ls, p + 8u, 0x00041820u); w4_wr32(ls, p + 12u, 0x11u);
        CK_ADD(CKS_DRAWN, 1); CK_ADD(CKS_TRIS, e->ntri);
    } else CK_ADD(CKS_EMPTY, 1);
    if (sem) {                                                   /* no vertex ring was used, so nothing to release behind the draw; then a barrier */
        u128 v = {0};
        w4_mfc_put(ctx, at + size, sem, 16u, tag);
        v._u32[0] = tag;   spu_wrch(ctx, MFC_TagID, v);
        v._u32[0] = 0xC0u; spu_wrch(ctx, MFC_Cmd, v);
    }
    w4_mfc_put(ctx, at, slot, size, tag);
    w4_call_lifted(ctx, w, w4_rd32(ls, w + 0xF0u), W4_SPU_FN(000074A0));
    return 1;
}

/* Before the program runs. */
static __attribute__((noinline)) void ck_enter(const uint8_t* ls, uint32_t w, CkRun* r, int mode)
{
    if (!(CK_ADD(CKS_JOBS, 1) & 63)) ck_say();
    if (!ck_read(ls, w, &r->job)) { CK_ADD(CKS_OTHER, 1); return; }
    uint64_t k0, k1;
    ck_key(ls, w, &r->job, &k0, &k1);
    if (r->job.arg[0x2B]) r->quads = w4_rd32(ls, r->job.in + r->job.arg[0x2B]);
    if (!r->job.blind) { r->camera = ck_camera(ls, r); if (r->camera && r->two_sided) CK_ADD(CKS_TWO, 1); }
    const uint32_t now = g_rsx_kept_pictures;
    int have = ck_find(k0, k1, &r->part);
    if (have && !cs_use(r->part.page, r->part.gen, now)) { CK_ADD(CKS_GONE, 1); ck_drop(k0, k1, r->part.gen); have = 0; }
    if (have) {
        r->state = CKR_CHECK;
        r->box = r->job.blind ? CK_BOX_INSIDE : r->camera ? (uint32_t)ck_box(r, &r->part) : CK_BOX_MIXED;
        if (!r->job.blind && r->box == CK_BOX_INSIDE && ck_behind(ls, r, &r->part)) { CK_ADD(CKS_QUADS, 1); r->box = CK_BOX_NOTHING; }
        if (mode == CK_COMPARE) return;
        r->state = CKR_NONE;
        if (r->box == CK_BOX_MIXED) { CK_ADD(CKS_MIXED, 1); return; }
        if (r->box == CK_BOX_INSIDE && ck_words(&r->part) * 4u > r->job.room) { CK_ADD(CKS_TIGHT, 1); return; }
        r->state = CKR_DRAW;
        return;
    }
    const uint32_t tag = (uint32_t)(k1 >> 32);
    volatile uint64_t* seen = &s_ck_seen[(uint32_t)(k0 >> 40) & (CK_SEEN - 1u)];
    const uint64_t was = *seen;
    if ((uint32_t)(was >> 32) != tag) { *seen = (uint64_t)tag << 32 | now; CK_ADD(CKS_FIRST, 1); return; }
    if (now - (uint32_t)was < CK_AGAIN) { CK_ADD(CKS_PASS, 1); return; }
    memset(&r->part, 0, sizeof r->part);
    r->part.k0 = k0; r->part.k1 = k1; r->part.blind = (uint8_t)r->job.blind;
    r->state = CKR_MAKE;
}

static void ck_unfit(CkRun* r) { CK_ADD(CKS_UNFIT, 1); r->state = CKR_NONE; }

/* Before the first op that leaves triangles out, or sends them: all of them, four halfwords each, and the box of the vertices. */
static __attribute__((noinline)) void ck_list(const uint8_t* ls, uint32_t w, CkRun* r)
{
    const uint32_t end = w4_rd32(ls, w + 0x114u), from = w4_rd32(ls, w + 0x118u), list = w4_rd32(ls, w + 0x110u) & 0x3FFFFu;
    const uint32_t nv = w4_rd32(ls, w + 0x104u), pos = w4_rd32(ls, w + 0x2B0u) & 0x3FFFFu, n = end / 3u;
    r->lists = 1;
    if (from || !n || end % 3u || n > CK_TRIS || !nv || nv > 4096u || (list & 7u) || list + 8u * n > SPU_LS_SIZE || w4_rd32(ls, w + 0x240u) || w4_rd32(ls, w + 0x1A0u)) { ck_unfit(r); return; }
    if (!t_ck_list && !(t_ck_list = (uint16_t*)malloc(6u * CK_TRIS))) { ck_unfit(r); return; }
    uint32_t most = 0;
    for (uint32_t t = 0; t < n; t++) {
        memcpy(t_ck_list + 3u * t, ls + list + 8u * t, 6);
        for (int i = 0; i < 3; i++) { const uint32_t v = __builtin_bswap16(t_ck_list[3u * t + i]); if (v > most) most = v; }
    }
    if (most >= nv) { ck_unfit(r); return; }
    r->tris = n;
    float lo[3] = { INFINITY, INFINITY, INFINITY }, hi[3] = { -INFINITY, -INFINITY, -INFINITY };
    if (!r->job.blind) {
        if ((pos & 15u) || pos + 16u * nv > SPU_LS_SIZE) { ck_unfit(r); return; }
        for (uint32_t v = 0; v < nv; v++) for (int i = 0; i < 3; i++) {
            const float f = ck_f(ls, pos + 16u * v + 4u * i);
            if (!(fabsf(f) < 1e30f)) { ck_unfit(r); return; }
            if (f < lo[i]) lo[i] = f;
            if (f > hi[i]) hi[i] = f;
        }
    }
    if (r->state == CKR_MAKE) { memcpy(r->part.lo, lo, 12); memcpy(r->part.hi, hi, 12); r->part.ntri = n; }
}

/* What the card would do with the kept triangles by the pass's rule, against what the job left over. In the job's own terms (cull kernel):
 * u = (Cx-Ax)(By-Ay) - (Cy-Ay)(Bx-Ax) on the screen, turned over by the pass's flag. */
static __attribute__((noinline)) void ck_facing(const uint8_t* ls, uint32_t w, const CkRun* r, const uint8_t* left)
{
    const uint32_t pos = w4_rd32(ls, w + 0x2B0u) & 0x3FFFFu;
    long long facing = 0, away = 0, lost = 0, big = 0;
    for (uint32_t t = 0; t < r->tris; t++) {
        double s[3][2];
        int ok = 1;
        for (int k = 0; k < 3 && ok; k++) {
            double p[3], q[4];
            for (int i = 0; i < 3; i++) p[i] = ck_f(ls, pos + 16u * __builtin_bswap16(t_ck_list[3u * t + k]) + 4u * i);
            ck_clip(r->m, p, q);
            if (!(q[3] > 1e-3) || !(q[2] > -q[3]) || !(q[2] < q[3])) { ok = 0; break; }
            s[k][0] = r->vp[0] * q[0] / q[3] + r->vp[1] - r->sc[0]; s[k][1] = r->vp[2] * q[1] / q[3] + r->vp[3] - r->sc[2];
        }
        if (!ok) continue;
        double u = (s[2][0] - s[0][0]) * (s[1][1] - s[0][1]) - (s[2][1] - s[0][1]) * (s[1][0] - s[0][0]);
        if (r->flip) u = -u;
        if (left[t]) { if (u > 0.02) facing++; else if (u < -0.02) away++; continue; }
        double lo[2], hi[2];
        for (int i = 0; i < 2; i++) { lo[i] = fmin(s[0][i], fmin(s[1][i], s[2][i])); hi[i] = fmax(s[0][i], fmax(s[1][i], s[2][i])); }
        if (hi[0] < 0 || hi[1] < 0 || lo[0] > r->sc[1] || lo[1] > r->sc[3]) continue;
        /* as wide as this at its narrowest: its area over its longest side */
        double side = 0;
        for (int k = 0; k < 3; k++) side = fmax(side, hypot(s[k][0] - s[(k + 1) % 3][0], s[k][1] - s[(k + 1) % 3][1]));
        if (u > 0 && u > side) lost++;
        if (u > 0 && u > 4 * side) { big++;
            static volatile long n;                              /* some of them, to look at */
            if (_InterlockedIncrement(&n) % 40 == 1)
                fprintf(stderr, "[car-keep] left out though facing: %.1f,%.1f %.1f,%.1f %.1f,%.1f | clip %.0f %.0f %.0f %.0f | view %.1f %.1f %.1f %.1f | turned %d, %u triangles, part %08X\n",
                        s[0][0], s[0][1], s[1][0], s[1][1], s[2][0], s[2][1], r->sc[0], r->sc[1], r->sc[2], r->sc[3], r->vp[0], r->vp[1], r->vp[2], r->vp[3], r->flip, r->tris, (unsigned)r->part.k0);
        }
    }
    CK_ADD(CKS_FRONT, facing); CK_ADD(CKS_BACK, away); CK_ADD(CKS_LOST, lost); CK_ADD(CKS_LOST_BIG, big);
}

/* Before the job sends anything: its vertices and the triangles left over stand in the local store. */
static __attribute__((noinline)) void ck_done(const uint8_t* ls, uint32_t w, CkRun* r)
{
    CkPart* e = &r->part;
    if (r->packs != 1 || !r->lists || !w4_rd32(ls, w + 0x410u) || w4_rd32(ls, w + 0x118u) || w4_rd32(ls, w + 0x420u)) { ck_unfit(r); return; }
    const uint32_t table = w4_rd32(ls, w + 0x2D0u), desc = table + w4_rd16(ls, table + 2u + r->slot * 2u), rows = w4_rd32(ls, w + 0x104u);
    const uint32_t nattr = w4_rd16(ls, desc), stride = w4_rd16(ls, desc + 2u), at = (w4_rd32(ls, w + 0xE0u) + w4_rd32(ls, w + 0x300u + r->slot * 4u)) & 0x3FFFFu;
    const uint32_t vlen = rows * stride, left_n = w4_rd32(ls, w + 0x114u) / 3u, list = w4_rd32(ls, w + 0x110u) & 0x3FFFFu;
    uint32_t attr[16] = { 0 };
    if (!nattr || nattr > 16u || !stride || stride > 256u || at + vlen > SPU_LS_SIZE || left_n > r->tris) { ck_unfit(r); return; }
    for (uint32_t i = 0; i < nattr; i++) { const uint32_t a = w4_rd32(ls, desc + 4u + 4u * i); attr[i] = (a >> 24) << 8 | (a & 0xFFu); if ((a & 0xFFu) >= stride) { ck_unfit(r); return; } }

    if (r->state == CKR_MAKE) {
        e->vlen = vlen;
        e->used = g_rsx_kept_pictures;
        if (!cs_new(((vlen + 127u) & ~127u) + 6u * r->tris, e->used, &e->page, &e->gen)) { CK_ADD(CKS_FULL, 1); return; }
        e->at = e->page << 12;
        for (uint32_t p = 0; p < s_cs[e->page].len; p++) g_rsx_kept_gen[e->page + p] = (uint32_t)e->gen;
        memcpy(ck_mem(e->at), ls + at, vlen); memcpy(ck_mem(ck_tris(e)), t_ck_list, 6u * r->tris);
 e->stride = stride; e->rows = rows; e->nattr = nattr; memcpy(e->attr, attr, sizeof attr);
        CK_ADD(CKS_MAKE, 1);
        ck_put(e);
        return;
    }
    /* the triangles left over: the kept ones in the same order, some of them missing */
    uint8_t left[CK_TRIS];
    uint32_t t = 0, n = 0;
    memset(left, 0, r->tris);
    for (; n < left_n; n++, t++) {
        while (t < r->tris && memcmp(t_ck_list + 3u * t, ls + list + 8u * n, 6)) t++;
        if (t == r->tris) break;
        left[t] = 1;
    }
    const int list_ok = e->ntri == r->tris && !memcmp(ck_mem(ck_tris(e)), t_ck_list, 6u * r->tris) && n == left_n;
    const int same = e->vlen == vlen && e->stride == stride && e->rows == rows && e->nattr == nattr && !memcmp(e->attr, attr, sizeof attr) && !memcmp(ck_mem(e->at), ls + at, vlen);
    CK_ADD(same && list_ok ? CKS_SAME : CKS_DIFF, 1); CK_ADD(CKS_LIST, !list_ok);
    const int none_wrong = r->box == CK_BOX_NOTHING && left_n;
    CK_ADD(r->box == CK_BOX_INSIDE ? CKS_INSIDE : r->box == CK_BOX_MIXED ? CKS_MIXED : none_wrong ? CKS_NOTHING_BAD : CKS_NOTHING, 1);
    if ((!same || !list_ok || none_wrong) && _InterlockedIncrement(&s_ck_said) <= 12) {
        uint32_t i = 0;
        while (i < vlen && i < e->vlen && ck_mem(e->at)[i] == ls[at + i]) i++;
        fprintf(stderr, "[car-keep] %s: part %016llX, %u vertices of %u bytes (kept %u of %u), first other byte %u, %u triangles (kept %u), %u left by the job, box %u\n",
                none_wrong ? "WRONG, not empty" : "DIFFERENT", (unsigned long long)e->k0, rows, stride, e->rows, e->stride, i, r->tris, e->ntri, left_n, r->box);
        fflush(stderr);
    }
    if (r->camera && !r->two_sided && r->box == CK_BOX_INSIDE && !r->quads) ck_facing(ls, w, r, left);
}
