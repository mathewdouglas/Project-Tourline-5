/* Diagnostic: how much of W4's vertex work repeats? Compiled into gt5p_native_w4_vm.c only
 * with the CMake option GT5P_W4_REUSE_PROBE (default OFF); then GT5P_W4_REUSE=1 turns it on.
 * It changes nothing the game sees.
 *
 * Every job's setup ops leave their inputs in the job's own workspace. The probe hashes them
 * in three layers and looks each layer up in a table of earlier jobs:
 *   mesh  stream header, vertex descriptors, unpacked vertices, skin weights, morph deltas
 *   pose  mesh + bone matrices + morph weights: all that the packed vertices depend on
 *   view  pose + frustum, MVP and dynamic matrices: all that the culled indices depend on
 * A pose hit whose packed vertices differ from the remembered ones is counted as a mismatch:
 * the key would then be incomplete, and a cache built on it would be wrong.
 *
 * Every 5 s it prints cost per op group and, for each layer, the share of the vertex cycles
 * whose key was seen within 10 ms (the same frame), within 60 ms (a recent frame), or before.
 */
#include <time.h>
#include <math.h>
#include <intrin.h>
#include <windows.h>

/* Four more layers, the pose with small changes left out: _B the blend between two levels of detail (op 13) in steps of
 * 1/32, _S the bone matrices to 2e-4, _BS both, _BL both and the blend only in its last 15% (gt5-recomp's rules, MIT). */
enum { RP_MESH, RP_POSE, RP_VIEW, RP_POSE_B, RP_POSE_S, RP_POSE_BS, RP_POSE_BL, RP_N };
enum { RP_G_UNPACK, RP_G_SKIN, RP_G_PACK, RP_G_INDEX, RP_G_PUBLISH, RP_G_REST, RP_GN };
#define RP_SLOTS 65536u

typedef struct {
    uint64_t key[RP_N];
    uint64_t cyc[RP_GN];
    uint64_t out, op[45], cpu0;
    uint32_t vertices, tri[3];   /* triangles after 0x0C, after 0x2C, after 0x25 */
    int occl, cull, blend, cam;  /* cam: the job reads a camera, or drops triangles by one */
} RpJob;

typedef struct { uint64_t key, out; uint32_t ms; } RpEntry;

static RpEntry s_rp_tab[RP_N][RP_SLOTS];
static volatile long s_rp_lock;
static uint64_t s_rp_cyc[RP_GN], s_rp_hit[RP_N][4], s_rp_jobs, s_rp_vertices, s_rp_bad, s_rp_same;
static uint64_t s_rp_op[45], s_rp_opn[45], s_rp_cpu, s_rp_tri[3], s_rp_none[2];
static uint64_t s_rp_blend;
/* Jobs without [0] and with [1] a camera: count, cycles of all ops, and of both the part whose pose (exact, and by the
 * loosest rule) was seen within 60 ms. Without a camera such a job could be left out whole. */
static uint64_t s_rp_cn[2], s_rp_cc[2], s_rp_chn[2][2], s_rp_chc[2][2];
static uint32_t s_rp_ms0;
static uint64_t s_rp_tsc0;

static int rp_on(void)
{
    static int on = -1;
    if (__builtin_expect(on < 0, 0)) {
        const char* e = getenv("GT5P_W4_REUSE");
        on = e && e[0] == '1';
    }
    return on;
}

static inline uint64_t rp_mix(uint64_t a, uint64_t b)
{
    unsigned __int64 hi;
    uint64_t lo = _umul128(a ^ 0x9E3779B97F4A7C15ull, b ^ 0xC2B2AE3D27D4EB4Full, &hi);
    return lo ^ hi;
}

static uint64_t rp_hash(uint64_t h, const uint8_t* ls, uint32_t addr, uint32_t n)
{
    addr &= 0x3FFFFu;
    if (n > 0x40000u - addr) n = 0x40000u - addr;
    const uint8_t* p = ls + addr;
    h = rp_mix(h, n);
    for (; n >= 16u; n -= 16u, p += 16) {
        uint64_t a, b;
        memcpy(&a, p, 8); memcpy(&b, p + 8, 8);
        h = rp_mix(h ^ a, b);
    }
    if (n) {
        uint64_t t[2] = { 0, 0 };
        memcpy(t, p, n);
        h = rp_mix(h ^ t[0], t[1]);
    }
    return h;
}

static float rp_f(const uint8_t* ls, uint32_t a) { const uint32_t u = w4_rd32(ls, a); float f; memcpy(&f, &u, 4); return f; }
static uint64_t rp_blend(uint64_t h, const uint8_t* ls, uint32_t a, int late)
{
    float t = rp_f(ls, a);
    if (late && t > 0.0f && t < 1.0f) t = t > 0.85f ? (t - 0.85f) / 0.15f : 0.0f;
    if (t > 0.0f && t < 1.0f) t = (float)(int)(t * 32.0f + 0.5f) / 32.0f;
    uint32_t u; memcpy(&u, &t, 4);
    return rp_hash(rp_mix(h, u), ls, a + 4u, 12u);
}
static uint64_t rp_bones(uint64_t h, const uint8_t* ls, uint32_t a, uint32_t n)
{
    for (uint32_t i = 0; i < n; i += 4u) h = rp_mix(h, (uint64_t)(int64_t)floorf(rp_f(ls, a + i) * 5000.0f + 0.5f) ^ ((uint64_t)i << 48));
    return h;
}

static inline int rp_group(uint8_t op)
{
    switch (op) {
    case 0x07: case 0x08: case 0x09: case 0x0A: case 0x14: case 0x18: return RP_G_UNPACK;
    case 0x19: case 0x21: case 0x23: return RP_G_SKIN;
    case 0x2A: return RP_G_PACK;
    case 0x0C: case 0x25: case 0x27: case 0x2C: return RP_G_INDEX;
    case 0x00: return RP_G_PUBLISH;
    default: return RP_G_REST;
    }
}

/* After an op ran: add what it read (left in the workspace) to the job's keys. `streams`
 * is +0x250 (unpacked stream count) before the op. */
static void rp_after(RpJob* j, const uint8_t* ls, uint32_t w, uint32_t pc, uint8_t op, uint32_t streams)
{
    uint64_t* k = j->key;
    if (op == 0x0E || op == 0x0F || op == 0x2B || op == 0x25 || op == 0x2C) j->cam = 1;
    if (op == 0x0C || op == 0x2C || op == 0x25) {
        const uint32_t n = (w4_rd32(ls, w + 0x114u) - w4_rd32(ls, w + 0x118u)) / 3u;
        if (op == 0x0C) j->tri[0] = j->tri[1] = j->tri[2] = n;
        else if (op == 0x2C) { j->tri[1] = j->tri[2] = n; j->occl = 1; }
        else { j->tri[2] = n; j->cull = 1; }
    }
    switch (op) {
    case 0x07:
        k[RP_MESH] = rp_hash(k[RP_MESH], ls, w + 0x100u, 12u);
        k[RP_MESH] = rp_hash(k[RP_MESH], ls, w + 0x360u, 80u);
        j->vertices = w4_rd32(ls, w + 0x100u);
        break;
    case 0x08:
        for (uint32_t f = 0x2D0u; f <= 0x2D4u; f += 4u) {
            const uint32_t d = w4_rd32(ls, w + f);
            if (d && w4_rd16(ls, pc + (f == 0x2D0u ? 2u : 4u))) k[RP_MESH] = rp_hash(k[RP_MESH], ls, d, w4_rd16(ls, d));
        }
        break;
    case 0x09: case 0x0A:
        for (uint32_t i = streams, n = w4_rd32(ls, w + 0x250u); i < n && i < 16u; i++) {
            k[RP_MESH] = rp_mix(k[RP_MESH], ls[(w + 0x2A0u + i) & 0x3FFFFu]);
            k[RP_MESH] = rp_hash(k[RP_MESH], ls, w4_rd32(ls, w + 0x260u + i * 4u), j->vertices * 16u);
        }
        break;
    case 0x14: {
        const uint32_t slot = ls[(pc + 1u) & 0x3FFFFu] >> 4, n = w4_rd16(ls, pc + 4u);
        k[RP_MESH] = rp_mix(k[RP_MESH], w4_rd32(ls, pc));
        if (!(ls[(pc + 1u) & 0x3FFFFu] & 0xFu)) k[RP_MESH] = rp_hash(k[RP_MESH], ls, w4_rd32(ls, w + 0x170u + slot * 4u), n * 2u);
        break;
    }
    case 0x18:
        k[RP_MESH] = rp_mix(k[RP_MESH], ls[(pc + 1u) & 0x3FFFFu]);
        k[RP_MESH] = rp_hash(k[RP_MESH], ls, w4_rd32(ls, w + 0x150u), w4_rd16(ls, pc + 4u));
        k[RP_MESH] = rp_hash(k[RP_MESH], ls, w4_rd32(ls, w + 0x154u), w4_rd16(ls, pc + 8u));
        k[RP_MESH] = rp_hash(k[RP_MESH], ls, w4_rd32(ls, w + 0x158u), w4_rd16(ls, pc + 12u));
        k[RP_MESH] = rp_hash(k[RP_MESH], ls, w4_rd32(ls, w + 0x15Cu),
                             (uint32_t)w4_rd16(ls, pc + 18u) << ((ls[(pc + 1u) & 0x3FFFFu] & 0xFu) ? 0 : 2));
        break;
    case 0x19:
        k[RP_POSE] = rp_hash(k[RP_POSE], ls, w4_rd32(ls, w + 0x160u), w4_rd16(ls, pc + 4u) * 48u);
        k[RP_POSE_B] = rp_hash(k[RP_POSE_B], ls, w4_rd32(ls, w + 0x160u), w4_rd16(ls, pc + 4u) * 48u);
        for (int l = RP_POSE_S; l <= RP_POSE_BL; l++) k[l] = rp_bones(k[l], ls, w4_rd32(ls, w + 0x160u), w4_rd16(ls, pc + 4u) * 48u);
        break;
    case 0x13: {
        const uint32_t a = w4_rd32(ls, w + 0x210u);
        const float t = rp_f(ls, a);
        j->blend = t > 0.0f && t < 1.0f;
        k[RP_POSE] = rp_hash(k[RP_POSE], ls, a, 16u); k[RP_POSE_S] = rp_hash(k[RP_POSE_S], ls, a, 16u);
        k[RP_POSE_B] = rp_blend(k[RP_POSE_B], ls, a, 0); k[RP_POSE_BS] = rp_blend(k[RP_POSE_BS], ls, a, 0);
        k[RP_POSE_BL] = rp_blend(k[RP_POSE_BL], ls, a, 1);
        break;
    }
    case 0x0E: k[RP_VIEW] = rp_hash(k[RP_VIEW], ls, w4_rd32(ls, w + 0x1E0u), 112u); break;
    case 0x0F: k[RP_VIEW] = rp_hash(k[RP_VIEW], ls, w4_rd32(ls, w + 0x1F0u), 64u); break;
    case 0x2B: {
        const uint32_t m = w4_rd32(ls, w + 0x244u);
        k[RP_VIEW] = rp_hash(k[RP_VIEW], ls, m, (w4_rd32(ls, m) << 6) + 16u);
        break;
    }
    case 0x2A: {
        /* the packed vertices, without the padding rows after the last one */
        const uint32_t slot = (w4_rd32(ls, pc) >> 20) & 7u, table = w4_rd32(ls, w + 0x2D0u);
        const uint32_t desc = table + w4_rd16(ls, table + 2u + slot * 2u), stride = w4_rd16(ls, desc + 2u);
        const uint32_t rows = w4_rd32(ls, w + 0x104u);
        const uint32_t dst = w4_rd32(ls, w + 0xE0u) + w4_rd32(ls, w + 0x300u + slot * 4u);
        j->out = rp_hash(rp_mix(rows, stride), ls, dst, rows * stride);
        break;
    }
    default: break;
    }
}

static void rp_report(uint32_t ms)
{
    const double s = (ms - s_rp_ms0) / 1000.0, tick = (double)(__rdtsc() - s_rp_tsc0);   /* cycles of the stretch: x / tick is CPU time per time */
    const uint64_t vtx = s_rp_cyc[RP_G_UNPACK] + s_rp_cyc[RP_G_SKIN] + s_rp_cyc[RP_G_PACK];
    fprintf(stderr, "[w4-reuse] %.0f jobs/s %.2fM vtx/s | CPU ms/s: unpack %.1f skin %.1f pack %.1f index+cull %.1f publish %.1f rest %.1f\n",
            s_rp_jobs / s, s_rp_vertices / s / 1e6, s_rp_cyc[RP_G_UNPACK] / tick * 1e3, s_rp_cyc[RP_G_SKIN] / tick * 1e3,
            s_rp_cyc[RP_G_PACK] / tick * 1e3, s_rp_cyc[RP_G_INDEX] / tick * 1e3, s_rp_cyc[RP_G_PUBLISH] / tick * 1e3,
            s_rp_cyc[RP_G_REST] / tick * 1e3);
    fprintf(stderr, "[w4-reuse]   real CPU of the jobs %.1f ms/s | triangles/s in %.2fM, after occluders %.2fM, after facing+view %.2fM | jobs/s emptied by occluders %.0f, by facing+view %.0f\n",
            s_rp_cpu / tick * 1e3, s_rp_tri[0] / s / 1e6, s_rp_tri[1] / s / 1e6, s_rp_tri[2] / s / 1e6, s_rp_none[0] / s, s_rp_none[1] / s);
    fprintf(stderr, "[w4-reuse]   per op, ms/s (calls/s):");
    for (int i = 0; i < 45; i++) if (s_rp_opn[i]) fprintf(stderr, " %02X %.0f (%.0f)", i, s_rp_op[i] / tick * 1e3, s_rp_opn[i] / s);
    fprintf(stderr, "\n");
    memset(s_rp_op, 0, sizeof s_rp_op); memset(s_rp_opn, 0, sizeof s_rp_opn); memset(s_rp_tri, 0, sizeof s_rp_tri);
    s_rp_cpu = s_rp_none[0] = s_rp_none[1] = 0;
    static const char* const name[RP_N] = { "mesh", "pose", "view", "pose, blend 1/32", "pose, bones 2e-4", "pose, both", "pose, both, late blend" };
    for (int l = 0; l < RP_N; l++)
        fprintf(stderr, "[w4-reuse]   %s seen: <=10ms %.1f%%, <=60ms %.1f%%, older %.1f%%, new %.1f%% of unpack+skin+pack\n", name[l],
                100.0 * s_rp_hit[l][0] / (vtx ? vtx : 1), 100.0 * s_rp_hit[l][1] / (vtx ? vtx : 1),
                100.0 * s_rp_hit[l][2] / (vtx ? vtx : 1), 100.0 * s_rp_hit[l][3] / (vtx ? vtx : 1));
    for (int c = 0; c < 2; c++) {
        const double n = (double)(s_rp_cn[c] ? s_rp_cn[c] : 1), y = (double)(s_rp_cc[c] ? s_rp_cc[c] : 1);
        fprintf(stderr, "[w4-reuse]   %s a camera: %.0f jobs/s, %.1f ms/s in all ops | pose seen <=60ms: %.1f%% of the jobs, %.1f%% of the time | loosest rule: %.1f%%, %.1f%%\n",
                c ? "with" : "without", s_rp_cn[c] / s, s_rp_cc[c] / tick * 1e3, 100.0 * s_rp_chn[c][0] / n, 100.0 * s_rp_chc[c][0] / y,
                100.0 * s_rp_chn[c][1] / n, 100.0 * s_rp_chc[c][1] / y);
    }
    memset(s_rp_cn, 0, sizeof s_rp_cn); memset(s_rp_cc, 0, sizeof s_rp_cc); memset(s_rp_chn, 0, sizeof s_rp_chn); memset(s_rp_chc, 0, sizeof s_rp_chc);
    fprintf(stderr, "[w4-reuse]   between two levels of detail: %.1f%% of the jobs\n", 100.0 * (double)s_rp_blend / (double)(s_rp_jobs ? s_rp_jobs : 1)); s_rp_blend = 0;
    fprintf(stderr, "[w4-reuse]   pose hits: %llu with the same packed vertices, %llu different\n",
            (unsigned long long)s_rp_same, (unsigned long long)s_rp_bad);
    fflush(stderr);
    memset(s_rp_cyc, 0, sizeof s_rp_cyc); memset(s_rp_hit, 0, sizeof s_rp_hit);
    s_rp_jobs = s_rp_vertices = s_rp_bad = s_rp_same = 0;
    s_rp_ms0 = ms; s_rp_tsc0 = __rdtsc();
}

static void rp_finish(RpJob* j)
{
    const uint64_t vtx = j->cyc[RP_G_UNPACK] + j->cyc[RP_G_SKIN] + j->cyc[RP_G_PACK];
    const uint32_t ms = (uint32_t)clock();
    uint64_t all = 0;
    ULONG64 cpu1 = 0;
    for (int g = 0; g < RP_GN; g++) all += j->cyc[g];
    QueryThreadCycleTime(GetCurrentThread(), &cpu1);
    j->key[RP_POSE] = rp_mix(j->key[RP_POSE], j->key[RP_MESH]);
    j->key[RP_VIEW] = rp_mix(j->key[RP_VIEW], j->key[RP_POSE]);
    for (int l = RP_POSE_B; l < RP_N; l++) j->key[l] = rp_mix(j->key[l], j->key[RP_MESH]);
    while (_InterlockedCompareExchange(&s_rp_lock, 1, 0)) _mm_pause();
    s_rp_blend += (uint64_t)j->blend; s_rp_cn[j->cam]++; s_rp_cc[j->cam] += all;
    if (!s_rp_tsc0) { s_rp_ms0 = ms; s_rp_tsc0 = __rdtsc(); }
    for (int l = 0; l < RP_N; l++) {
        RpEntry* e = &s_rp_tab[l][(j->key[l] >> 20) & (RP_SLOTS - 1u)];
        int age = 3;
        if (e->key == j->key[l]) {
            age = ms - e->ms <= 10u ? 0 : ms - e->ms <= 60u ? 1 : 2;
            if (l == RP_POSE) { if (e->out == j->out) s_rp_same++; else s_rp_bad++; }
        }
        s_rp_hit[l][age] += vtx;
        if (age < 2 && (l == RP_POSE || l == RP_POSE_BL)) { s_rp_chn[j->cam][l != RP_POSE]++; s_rp_chc[j->cam][l != RP_POSE] += all; }
        e->key = j->key[l]; e->out = j->out; e->ms = ms;
    }
    for (int g = 0; g < RP_GN; g++) s_rp_cyc[g] += j->cyc[g];
    for (int i = 0; i < 45; i++) if (j->op[i]) { s_rp_op[i] += j->op[i]; s_rp_opn[i]++; }
    for (int i = 0; i < 3; i++) s_rp_tri[i] += j->tri[i];
    s_rp_none[0] += j->tri[0] && !j->tri[1]; s_rp_none[1] += j->tri[1] && !j->tri[2];
    s_rp_cpu += cpu1 - j->cpu0;
    s_rp_jobs++; s_rp_vertices += j->vertices;
    if (ms - s_rp_ms0 >= 5000u) rp_report(ms);
    _InterlockedExchange(&s_rp_lock, 0);
}

/* GT5P_W4_SKIP_TEST=<percent>[,<percent>..] with GT5P_AB=8f and GT5P_AB_ARMS=<how many>: the most that keeping finished
 * parts could give. While the state is "on", so many percent of the jobs, picked at random, publish a draw of nothing right
 * after they have read their own block: no vertices, no triangles, nothing for the walker to copy. Cars flicker. */
extern volatile int g_ps3_ab, g_ps3_ab_arm;
static volatile long s_rp_empty;

static int rp_skip_now(void)
{
    static int n = -1, pct[8];
    static _Thread_local uint32_t rnd;
    if (__builtin_expect(n < 0, 0)) {
        const char* e = getenv("GT5P_W4_SKIP_TEST");
        int k = 0;
        while (e && *e && k < 8) { pct[k++] = atoi(e); e = strchr(e, ','); if (e) e++; }
        n = k;
    }
    if (!n || g_ps3_ab != 1) return 0;
    const int a = g_ps3_ab_arm;
    if (!rnd) rnd = (uint32_t)__rdtsc() | 1u;
    rnd ^= rnd << 13; rnd ^= rnd >> 17; rnd ^= rnd << 5;
    return (int)(rnd % 100u) < pct[a >= 1 && a <= n ? a - 1 : 0];
}

/* After op 0x04. 1: published as empty, the job is done; 0: run the job. */
static int rp_publish_none(spu_context* ctx, uint32_t w)
{
    uint8_t* ls = ctx->ls;
    const uint32_t jd = w4_rd32(ls, w + 0x1D0u), slot = w4_rd32(ls, jd + 0x20u), size = w4_rd32(ls, jd + 0x24u), sem = w4_rd32(ls, jd + 0x28u);
    if (jd < 0x10000u || jd >= 0x3FF00u || w4_rd32(ls, jd + 0x18u) || w4_rd32(ls, w + 0x420u) || !slot || !size || size > 0x1000u || (size & 3u)) return 0;
    w4_wr32(ls, w + 0x114u, 0u); w4_wr32(ls, w + 0x118u, 0u);
    w4_op_27(ctx, w);                          /* takes the output buffer, as every job does, for no triangles */
    for (uint32_t i = 0; i < 16u; i++) w4_wr32(ls, w + 0x440u + i * 4u, 0u);
    w4_wr32(ls, w + 0x430u, 0u);
    const uint32_t c0 = w4_rd32(ls, w + 0xC0u), tag = ls[(w + (c0 & ~3u) + 0xC4u) & 0x3FFFFu];
    uint32_t at = (w4_rd32(ls, w + 0xD0u) + 127u) & ~127u;
    if (sem) {                                 /* the vertex ring stays where it is; the graphics side still waits for its release */
        const uint32_t m = 1u << (w4_rd32(ls, w + 0x98u) & 31u);
        u128 v = {0};
        v._u32[0] = m;  spu_wrch(ctx, MFC_WrTagMask, v);
        v._u32[0] = 0u; spu_wrch(ctx, MFC_WrTagUpdate, v);
        while (spu_rdch(ctx, MFC_RdTagStat)._u32[0] != m) {}
        w4_wr32(ls, at, 0x00041D6Cu);       w4_wr32(ls, at + 4u, w4_rd32(ls, w + 0x8Cu) & 0xFF0u);
        w4_wr32(ls, at + 8u, 0x00041D74u);  w4_wr32(ls, at + 12u, w4_rd32(ls, w + 0x88u));
        w4_mfc_put(ctx, at, sem, 16u, tag);
        at += 128u;
    }
    at += (slot - at) & 127u;
    if (at + size > SPU_LS_SIZE) return 0;
    memset(ls + at, 0, size);
    w4_mfc_put(ctx, at, slot, size, tag);
    w4_wr32(ls, w + 0xD0u, (at + size + 127u) & ~127u);
    w4_wr32(ls, w + 0xE0u, (at + size + 127u) & ~127u);
    const long n = _InterlockedIncrement(&s_rp_empty);
    if (n == 1 || n % 1000000 == 0) { fprintf(stderr, "[w4-skip] %ld jobs published as empty\n", n); fflush(stderr); }
    return 1;
}
