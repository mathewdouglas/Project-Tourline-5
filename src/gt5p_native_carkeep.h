/* GT5P_CAR_KEEP: car parts kept finished between pictures (part of gt5p_native_w4_vm.c; docs/plan-kept-cars.md).
 *
 * The method, the reading of the job's input and the tests of a part's box are after gt5-recomp's native_carkeep.h
 * (MIT, third_party_notices/gt5-recomp-LICENSE.txt).
 *
 * A W4 job makes the same vertices again whenever the same part comes with the same pose. The camera and the car's place only
 * decide which triangles are left out. So a part that comes again in a later picture can be drawn from what an earlier job made.
 *
 * GT5P_CAR_KEEP=0 (default): off.
 * GT5P_CAR_KEEP=2: compare only. Every job runs as always. What a kept part would have drawn is held against what the job made:
 *   - the vertices, their layout and the list of triangles before any is left out: byte for byte;
 *   - every triangle the job leaves over is one of the kept ones, in the same order;
 *   - where the part's box says "draw nothing", the job has no triangle left;
 *   - the facing rule the graphics card would get drops no triangle that the job leaves over.
 * Nothing of it is drawn, and the game sees no difference. Every 5 s "[car-keep] ..".
 */
#include <math.h>
#include <windows.h>

unsigned long long rsx_d3d12_backend_present_count(void);

enum { CK_OFF = 0, CK_COMPARE = 2 };
enum { CKR_NONE, CKR_MAKE, CKR_CHECK };
enum { CK_BOX_MIXED, CK_BOX_INSIDE, CK_BOX_NOTHING };
#define CK_SETS   16384u                /* of 4 */
#define CK_SEEN   65536u
#define CK_AGAIN  2u                    /* pictures between two sightings before a part counts as coming again */
#define CK_TRIS   8192u
#define CK_MEMORY (192ull << 20)        /* compare only: nothing is given back, so stop here */

typedef struct {
    uint64_t k0, k1;                    /* k1 0: empty */
    uint8_t* mem;                       /* the vertices, then the triangles: three BE halfwords each */
    uint32_t vlen, ntri, stride, rows, used;
    uint32_t nattr, attr[16];           /* place in the job's attribute names << 8 | offset in a vertex, in the order they are written */
    float lo[3], hi[3];
    uint8_t blind;                      /* its program has no camera */
} CkPart;

/* the job's input: what stands where */
typedef struct {
    uint32_t in, end, arg[45], prog, prog_len, nmat, mat0;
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
       CKS_INSIDE, CKS_QUADS, CKS_TWO, CKS_FRONT, CKS_BACK, CKS_LOST, CKS_LOST_BIG, CKS_BYTES, CKS_CYC, CKS_CYC_AGAIN, CKS_N };
static volatile long long s_ck[CKS_N];
#define CK_ADD(k, n) _InterlockedExchangeAdd64(&s_ck[k], (long long)(n))
static CkPart* s_ck_part;
static volatile uint64_t* s_ck_seen;
static volatile long s_ck_lock[64], s_ck_said;
static _Thread_local uint16_t* t_ck_list;

static int ck_mode(void)
{
    static volatile int mode = -1;
    static volatile long once;
    if (__builtin_expect(mode >= 0, 1)) return mode;
    if (_InterlockedExchange(&once, 1)) { while (mode < 0) _mm_pause(); return mode; }
    const char* e = getenv("GT5P_CAR_KEEP");
    int m = e && atoi(e) == CK_COMPARE ? CK_COMPARE : CK_OFF;
    if (m) {
        s_ck_part = (CkPart*)calloc(CK_SETS * 4u, sizeof *s_ck_part);
        s_ck_seen = (volatile uint64_t*)calloc(CK_SEEN, sizeof *s_ck_seen);
        if (!s_ck_part || !s_ck_seen) m = CK_OFF;
        fprintf(stderr, "[car-keep] %s\n", m ? "compare only: every car part is made as always" : "no memory, off");
        fflush(stderr);
    }
    mode = m;
    return m;
}

static inline void ck_lock(volatile long* l)
{
    for (uint32_t n = 0; _InterlockedExchange(l, 1); ) while (*l) { if (++n & 255u) _mm_pause(); else SwitchToThread(); }
}
static inline void ck_unlock(volatile long* l) { _InterlockedExchange(l, 0); }
static inline float ck_f(const uint8_t* ls, uint32_t a) { const uint32_t u = w4_rd32(ls, a); float f; memcpy(&f, &u, 4); return f; }

/* ---- the key: 128 bits */
typedef struct { uint64_t a, b; } CkHash;
static inline uint64_t ck_mul(uint64_t x, uint64_t y) { uint64_t hi, lo = _umul128(x, y, &hi); return lo ^ hi; }
static void ck_hash(CkHash* h, const uint8_t* p, uint32_t n)
{
    uint64_t a = h->a ^ n, b = h->b + n;
    for (; n; ) {
        uint64_t t[2] = { 0, 0 };
        const uint32_t k = n < 16u ? n : 16u;
        memcpy(t, p, k); p += k; n -= k;
        a = ck_mul(a ^ t[0] ^ 0x9E3779B97F4A7C15ull, t[1] ^ 0xE7037ED1A0B428DBull) + b;
        b = ck_mul(b ^ t[1] ^ 0x8EBC6AF09C88C6E3ull, (t[0] ^ 0x589965CC75374CC3ull) + a);
    }
    h->a = a; h->b = b;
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
    return w4_rd32(ls, in + 0x118u) == 0u;                       /* else: drawn only if a report says so */
}

static void ck_key(const uint8_t* ls, uint32_t w, const CkJob* j, uint64_t* k0, uint64_t* k1)
{
    CkHash h = { 0x4341524B45455031ull, 0x2D358DCCAA6C78A5ull };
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
    *k0 = ck_mul(h.a ^ 0xA0761D6478BD642Full, h.b | 1u); *k1 = h.b | 1u;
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
    for (int i = 0; i < 4 && !hit; i++) if (s[i].k0 == k0 && s[i].k1 == k1) { s[i].used = (uint32_t)rsx_d3d12_backend_present_count(); *out = s[i]; hit = 1; }
    ck_unlock(ck_set_lock(k0));
    return hit;
}
static void ck_put(const CkPart* n)
{
    CkPart *s = ck_set(n->k0), *to = NULL;
    ck_lock(ck_set_lock(n->k0));
    for (int i = 0; i < 4; i++) if (!s[i].k1 || (s[i].k0 == n->k0 && s[i].k1 == n->k1)) { to = &s[i]; break; }
    if (to && !to->k1) *to = *n;                                 /* compare only: a full set stays, another job's memory is never taken */
    else { free(n->mem); CK_ADD(CKS_BYTES, -(long long)(n->vlen + 6u * n->ntri)); }
    ck_unlock(ck_set_lock(n->k0));
}

static void ck_say(void)
{
    static volatile long lock;
    static unsigned long long next;
    static long long was[CKS_N];
    static uint32_t was_p;
    const unsigned long long ms = GetTickCount64();
    if (ms < next || _InterlockedExchange(&lock, 1)) return;
    if (ms >= next) {
        long long d[CKS_N];
        const uint32_t p = (uint32_t)rsx_d3d12_backend_present_count();
        for (int i = 0; i < CKS_N; i++) { const long long v = s_ck[i]; d[i] = v - was[i]; was[i] = v; }
        const double n = p != was_p ? p - was_p : 1;
        if (next && d[CKS_JOBS])
            fprintf(stderr, "[car-keep] a picture: %.0f parts; come again %.0f (between the planes %.0f, nothing to draw %.0f, across a plane %.0f), first seen %.0f, again in the same picture %.0f, "
                    "kept now %.0f, unfit %.0f, not read %.0f, no room %.0f | %.1f MB kept | two-sided %.0f, behind an occluder %.0f\n"
                    "[car-keep]   so far: the same %lld, DIFFERENT %lld (triangles %lld) | \"nothing\" right %lld, WRONG %lld | triangles left by the job: facing %lld, AWAY %lld | "
                    "left out by it though facing, on the screen and over a pixel wide: %lld, over 4 pixels wide: %lld | time of the parts that come again %.1f%% of all\n",
                    d[CKS_JOBS] / n, (d[CKS_INSIDE] + d[CKS_NOTHING] + d[CKS_NOTHING_BAD] + d[CKS_MIXED]) / n, d[CKS_INSIDE] / n, (d[CKS_NOTHING] + d[CKS_NOTHING_BAD]) / n, d[CKS_MIXED] / n,
                    d[CKS_FIRST] / n, d[CKS_PASS] / n, d[CKS_MAKE] / n, d[CKS_UNFIT] / n, d[CKS_OTHER] / n, d[CKS_FULL] / n, s_ck[CKS_BYTES] / 1048576.0, d[CKS_TWO] / n, d[CKS_QUADS] / n,
                    s_ck[CKS_SAME], s_ck[CKS_DIFF], s_ck[CKS_LIST], s_ck[CKS_NOTHING], s_ck[CKS_NOTHING_BAD], s_ck[CKS_FRONT], s_ck[CKS_BACK], s_ck[CKS_LOST], s_ck[CKS_LOST_BIG],
                    d[CKS_CYC] ? 100.0 * (double)d[CKS_CYC_AGAIN] / (double)d[CKS_CYC] : 0.0);
        fflush(stderr);
        was_p = p;
        next = ms + 5000u;
    }
    _InterlockedExchange(&lock, 0);
}

/* ---- the job */
/* Before the program runs. */
static __attribute__((noinline)) void ck_enter(const uint8_t* ls, uint32_t w, CkRun* r)
{
    if (!(CK_ADD(CKS_JOBS, 1) & 63)) ck_say();
    if (!ck_read(ls, w, &r->job)) { CK_ADD(CKS_OTHER, 1); return; }
    uint64_t k0, k1;
    ck_key(ls, w, &r->job, &k0, &k1);
    if (r->job.arg[0x2B]) r->quads = w4_rd32(ls, r->job.in + r->job.arg[0x2B]);
    if (!r->job.blind) { r->camera = ck_camera(ls, r); if (r->camera && r->two_sided) CK_ADD(CKS_TWO, 1); }
    if (ck_find(k0, k1, &r->part)) {
        r->state = CKR_CHECK;
        r->box = r->job.blind ? CK_BOX_INSIDE : r->camera ? (uint32_t)ck_box(r, &r->part) : CK_BOX_MIXED;
        if (!r->job.blind && r->box == CK_BOX_INSIDE && ck_behind(ls, r, &r->part)) { CK_ADD(CKS_QUADS, 1); r->box = CK_BOX_NOTHING; }
        return;
    }
    const uint32_t now = (uint32_t)rsx_d3d12_backend_present_count(), tag = (uint32_t)(k1 >> 32);
    volatile uint64_t* seen = &s_ck_seen[(uint32_t)(k0 >> 40) & (CK_SEEN - 1u)];
    const uint64_t was = *seen;
    if ((uint32_t)(was >> 32) != tag) { *seen = (uint64_t)tag << 32 | now; CK_ADD(CKS_FIRST, 1); return; }
    if (now - (uint32_t)was < CK_AGAIN) { CK_ADD(CKS_PASS, 1); return; }
    if (s_ck[CKS_BYTES] > (long long)CK_MEMORY) { CK_ADD(CKS_FULL, 1); return; }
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
        if (u > 0 && u > 4 * side) big++;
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
        e->mem = (uint8_t*)malloc(vlen + 6u * r->tris);
        if (!e->mem) { ck_unfit(r); return; }
        memcpy(e->mem, ls + at, vlen); memcpy(e->mem + vlen, t_ck_list, 6u * r->tris);
        e->vlen = vlen; e->stride = stride; e->rows = rows; e->nattr = nattr; memcpy(e->attr, attr, sizeof attr);
        e->used = (uint32_t)rsx_d3d12_backend_present_count();
        CK_ADD(CKS_MAKE, 1); CK_ADD(CKS_BYTES, vlen + 6u * r->tris);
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
    const int list_ok = e->ntri == r->tris && !memcmp(e->mem + e->vlen, t_ck_list, 6u * r->tris) && n == left_n;
    const int same = e->vlen == vlen && e->stride == stride && e->rows == rows && e->nattr == nattr && !memcmp(e->attr, attr, sizeof attr) && !memcmp(e->mem, ls + at, vlen);
    CK_ADD(same && list_ok ? CKS_SAME : CKS_DIFF, 1); CK_ADD(CKS_LIST, !list_ok);
    const int none_wrong = r->box == CK_BOX_NOTHING && left_n;
    CK_ADD(r->box == CK_BOX_INSIDE ? CKS_INSIDE : r->box == CK_BOX_MIXED ? CKS_MIXED : none_wrong ? CKS_NOTHING_BAD : CKS_NOTHING, 1);
    if ((!same || !list_ok || none_wrong) && _InterlockedIncrement(&s_ck_said) <= 12) {
        uint32_t i = 0;
        while (i < vlen && i < e->vlen && e->mem[i] == ls[at + i]) i++;
        fprintf(stderr, "[car-keep] %s: part %016llX, %u vertices of %u bytes (kept %u of %u), first other byte %u, %u triangles (kept %u), %u left by the job, box %u\n",
                none_wrong ? "WRONG, not empty" : "DIFFERENT", (unsigned long long)e->k0, rows, stride, e->rows, e->stride, i, r->tris, e->ntri, left_n, r->box);
        fflush(stderr);
    }
    if (r->camera && !r->two_sided && r->box == CK_BOX_INSIDE && !r->quads) ck_facing(ls, w, r, left);
}
