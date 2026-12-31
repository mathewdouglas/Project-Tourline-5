/* Offline test of rsx_depth_exact.h (z made from the same row as w, RSX_DEPTH_EXACT). Run it through depth_exact.py. */
#include <stdio.h>
#include <stdlib.h>
#define RSX_DEPTH_NO(why) do { s_why = (why); return 0; } while (0)
static int s_why;
#include "rsx_depth_exact.h"

static int bad;
#define CHECK(c, ...) do { if (!(c)) { bad++; printf("FAILED line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* One instruction: vector op, constant row, input, sources (type | swizzle << 8 | temporary << 2), mask, output (-1: temporary t) */
enum { X = 8, Y = 4, Z = 2, W = 1, WHOLE = 0x1B00, IN = 2 | WHOLE, CONST = 3 | WHOLE };
#define TMP(n) (1u | (n) << 2 | WHOLE)
typedef struct { unsigned d[4]; } Ins;
static Ins ins(unsigned vec, unsigned c, unsigned in, unsigned s0, unsigned s1, unsigned mask, int out, unsigned t, int indexed, int end)
{
    Ins i = { { 0 } };
    i.d[0] = (out >= 0 ? 1u << 30 : 0u) | (out >= 0 ? 63u : t) << 15 | 7u << 10;
    i.d[1] = vec << 22 | c << 12 | in << 8 | (s0 >> 9 & 0xFFu);
    i.d[2] = (s0 & 0x1FFu) << 23 | s1 << 6;
    i.d[3] = mask << 13 | 63u << 7 | (out >= 0 ? (unsigned)out : 31u) << 2 | (indexed ? 2u : 0u) | (end ? 1u : 0u);
    return i;
}
static unsigned rows(const Ins* p, int n) { return rsx_vp_depth_rows((const unsigned char*)p, (unsigned)n * 16u); }
static void programs(void)
{
    const unsigned yes = 1u << 31 | 7u << 16 | 6u;
    Ins p[8];
    p[0] = ins(7, 4, 0, IN, CONST, X, 0, 0, 0, 0); p[1] = ins(7, 5, 0, IN, CONST, Y, 0, 0, 0, 0);
    p[2] = ins(7, 6, 0, IN, CONST, Z, 0, 0, 0, 0); p[3] = ins(7, 7, 0, IN, CONST, W, 0, 0, 0, 0);
    p[4] = ins(1, 9, 3, IN, 0, 15, 7, 0, 0, 1);
    CHECK(rows(p, 5) == yes, "plain matrix: %x why %d", rows(p, 5), s_why);
    Ins q[8]; memcpy(q, p, sizeof q); q[3] = ins(7, 7, 1, IN, CONST, W, 0, 0, 0, 0);
    CHECK(!rows(q, 5), "z and w of different attributes");
    memcpy(q, p, sizeof q); q[4] = ins(1, 6, 3, CONST, 0, 15, 7, 0, 0, 1);
    CHECK(!rows(q, 5), "the z row is read a second time");
    memcpy(q, p, sizeof q); q[4] = ins(1, 2, 3, CONST, 0, 15, 7, 0, 1, 1);
    CHECK(!rows(q, 5), "indexed constants may reach the z row");
    memcpy(q, p, sizeof q); q[4] = ins(1, 60, 3, CONST, 0, 15, 7, 0, 1, 1);
    CHECK(rows(q, 5) == yes, "indexed constants above the matrix");
    memcpy(q, p, sizeof q); q[2] = ins(7, 6, 0, IN, CONST, Z, 0, 0, 1, 0);
    CHECK(!rows(q, 5), "the matrix itself is indexed");
    memcpy(q, p, sizeof q); q[4] = ins(3, 9, 0, IN, CONST, Z, 0, 0, 0, 1);
    CHECK(!rows(q, 5), "z is written again");
    memcpy(q, p, sizeof q); q[2] = ins(7, 6, 0, IN, 3u | 0x1E00u, Z, 0, 0, 0, 0);
    CHECK(!rows(q, 5), "another order of the numbers");
    Ins t[8]; t[0] = ins(1, 0, 0, IN, 0, 15, -1, 2, 0, 0);
    for (int i = 0; i < 4; i++) t[1 + i] = ins(7, 4u + (unsigned)i, 0, TMP(2), CONST, 8u >> i, 0, 0, 0, i == 3);
    CHECK(rows(t, 5) == yes, "position in a temporary: why %d", s_why);
    memcpy(q, t, sizeof q); for (int i = 0; i < 4; i++) q[1 + i] = ins(6, 4u + (unsigned)i, 0, 1u | 2u << 2 | 0x1800u, CONST, 8u >> i, 0, 0, 0, i == 3);
    CHECK(rows(q, 5) == yes, "DPH: why %d", s_why);
    q[4] = t[4]; CHECK(!rows(q, 5), "DPH for z, DP4 for w");
    Ins u[8]; memcpy(u, t, 4 * sizeof *t); u[4] = ins(1, 0, 1, IN, 0, 15, -1, 2, 0, 0); u[5] = t[4];
    CHECK(!rows(u, 6), "the temporary changes between z and w");
    CHECK(!rows(p, 4), "no end");
}

static double rnd(void) { return rand() / (double)RAND_MAX; }
static float dp4(const float* v, const float* r) { return v[0] * r[0] + v[1] * r[1] + v[2] * r[2] + r[3]; }
static double depth(const float* v, const float* z, const float* w, float s, float o) { const float cz = dp4(v, z), cw = dp4(v, w); const float p = cz * s + cw * o; return (double)p / cw * 16777215.0; }
/* A sign's back and its letters lie in one plane but have other corners. How far apart are their depths, in steps of the buffer? */
static void signs(void)
{
    double worst[2] = { 0, 0 }, off = 0; int kept = 0, all = 0;
    RsxDepthViews views; memset(&views, 0, sizeof views);
    for (unsigned pic = 1; pic <= 400; pic++) {
        const double a = rnd() * 6.283, pitch = (rnd() - 0.5) * 0.3, n = 0.25, f = 2500.0;
        const double k = f / (f - n), d = -n * f / (f - n);
        const double dir[3] = { sin(a) * cos(pitch), sin(pitch), cos(a) * cos(pitch) };
        const double eye[3] = { (rnd() - 0.5) * 1200, rnd() * 20, (rnd() - 0.5) * 1200 };
        double t = 0; for (int i = 0; i < 3; i++) t += dir[i] * eye[i];
        const float w[4] = { (float)dir[0], (float)dir[1], (float)dir[2], (float)-t };
        const float z[4] = { (float)(k * dir[0]), (float)(k * dir[1]), (float)(k * dir[2]), (float)(-k * t + d) };
        float s = 1.0f, o = 0.0f, row[4]; all++;
        if (!rsx_depth_exact(&views, pic, z, w, &s, &o, row)) continue;
        kept++;
        const double far = 20 + rnd() * 80, side[3] = { cos(a), 0, -sin(a) }, up[3] = { 0, 1, 0 };
        float c[2][3][3];
        for (int g = 0; g < 2; g++) for (int j = 0; j < 3; j++) { const double sx = (rnd() - 0.5) * 6, sy = (rnd() - 0.5) * 4;
            for (int i = 0; i < 3; i++) c[g][j][i] = (float)(eye[i] + dir[i] * far + side[i] * sx + up[i] * sy); }
        for (int mode = 0; mode < 2; mode++) {                                    /* each triangle's depth at the sign's middle */
            double m[2];
            for (int g = 0; g < 2; g++) {
                double px[3], py[3], pz[3];
                for (int j = 0; j < 3; j++) { const float* v = c[g][j]; const double cw = dp4(v, w); double sx = 0, sy = 0;
                    for (int i = 0; i < 3; i++) { sx += (v[i] - eye[i]) * side[i]; sy += (v[i] - eye[i]) * up[i]; }
                    px[j] = sx / cw; py[j] = sy / cw; pz[j] = mode ? depth(v, row, w, s, o) : depth(v, z, w, 1.0f, 0.0f);
                    if (mode) { const double cw2 = (double)v[0] * w[0] + (double)v[1] * w[1] + (double)v[2] * w[2] + w[3]; const double e = fabs(pz[j] - (k + d / cw2) * 16777215.0); if (e > off) off = e; } }
                const double det = (px[1] - px[0]) * (py[2] - py[0]) - (px[2] - px[0]) * (py[1] - py[0]);
                if (fabs(det) < 1e-4) { m[g] = m[0]; continue; }
                /* the plane through the corners, at the middle */
                const double b1 = ((0 - px[0]) * (py[2] - py[0]) - (px[2] - px[0]) * (0 - py[0])) / det, b2 = ((px[1] - px[0]) * (0 - py[0]) - (0 - px[0]) * (py[1] - py[0])) / det;
                m[g] = b1 < -1 || b1 > 2 || b2 < -1 || b2 > 2 ? -1 : pz[0] + b1 * (pz[1] - pz[0]) + b2 * (pz[2] - pz[0]);
            }
            if (m[0] >= 0 && m[1] >= 0 && fabs(m[0] - m[1]) > worst[mode]) worst[mode] = fabs(m[0] - m[1]);
        }
    }
    printf("signs: %d of %d matrices; largest gap between letters and back %.1f steps, with exact depth %.1f; furthest from the true depth %.0f steps\n", kept, all, worst[0], worst[1], off);
    CHECK(kept > all * 9 / 10, "matrices refused");
    CHECK(worst[1] < 8 && worst[1] * 4 < worst[0], "no gain");
    CHECK(off < 200, "the depth has moved");
}
/* The same thing drawn through its own matrix and through one twice as large must stay at one depth. */
static void passes(void)
{
    RsxDepthViews v; memset(&v, 0, sizeof v);
    const float z[4] = { 0.6000521f, 0, 0.8000695f, -487.26f }, w[4] = { 0.6f, 0, 0.8f, -487.0f };
    float z2[4], w2[4], a[4], b[4], s1 = 1, o1 = 0, s2 = 1, o2 = 0, s3 = 1, o3 = 0, c[4];
    for (int i = 0; i < 4; i++) { z2[i] = 2 * z[i]; w2[i] = 2 * w[i]; }
    CHECK(rsx_depth_exact(&v, 1, z, w, &s1, &o1, a) && rsx_depth_exact(&v, 1, z, w, &s2, &o2, b) && s1 == s2 && o1 == o2 && !memcmp(a, b, sizeof a), "two passes differ");
    CHECK(rsx_depth_exact(&v, 1, z2, w2, &s3, &o3, c) && v.n == 1, "a scaled matrix is another view");
    const float flat[4] = { 0, 0, 0, 1 };
    CHECK(!rsx_depth_exact(&v, 1, z, flat, &s1, &o1, a), "a flat picture was changed");
}
int main(int argc, char** argv)
{
    int why[16] = { 0 };
    for (int i = 1; i < argc; i++) {
        static unsigned char b[1 << 14]; FILE* f = fopen(argv[i], "rb"); if (!f) continue;
        const unsigned n = (unsigned)fread(b, 1, sizeof b, f); fclose(f); s_why = 0;
        const unsigned r = rsx_vp_depth_rows(b, n); const char* s = strrchr(argv[i], 'v');
        why[r ? 0 : s_why]++; printf("%s why %d z %u w %u\n", s ? s : argv[i], s_why, r & 511u, r >> 16 & 511u);
    }
    if (argc > 1) { printf("allowed %d", why[0]); for (int i = 1; i < 16; i++) if (why[i]) printf(", reason %d: %d", i, why[i]); printf("\n"); return 0; }
    programs(); signs(); passes();
    printf(bad ? "depth_exact: %d FAILED\n" : "depth_exact: all passed\n", bad);
    return bad != 0;
}
