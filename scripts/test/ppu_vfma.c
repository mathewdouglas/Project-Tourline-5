/* ppu_vfma4, ppu_vfnms4 and ppu_fma1 (runtime/ppu/ppu_vfma.h) against the CPU's own FMA instruction. No game data. */
#include <immintrin.h>
#include <intrin.h>
#include <stdio.h>
#include <string.h>
#include <windows.h>
#include "ppu_vfma.h"

static uint64_t s = 0x9E3779B97F4A7C15ull;
static uint32_t rnd(void) { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return (uint32_t)(s >> 16); }
static float fb(uint32_t v) { float f; memcpy(&f, &v, 4); return f; }
static uint32_t bf(float f) { uint32_t v; memcpy(&v, &f, 4); return v; }
__attribute__((target("fma"))) static void hw(float* d, const float* a, const float* c, const float* b, int nms)
{
    __m128 A = _mm_loadu_ps(a), C = _mm_loadu_ps(c), B = _mm_loadu_ps(b);
    __m128 r = nms ? _mm_xor_ps(_mm_fmsub_ps(A, C, B), _mm_set1_ps(-0.0f)) : _mm_fmadd_ps(A, C, B);
    _mm_storeu_ps(d, r);
}
__attribute__((target("fma"))) static double hw1(double a, double c, double b) { return _mm_cvtsd_f64(_mm_fmadd_sd(_mm_set_sd(a), _mm_set_sd(c), _mm_set_sd(b))); }
static double db(uint64_t v) { double f; memcpy(&f, &v, 8); return f; }
static uint64_t bd(double f) { uint64_t v; memcpy(&v, &f, 8); return v; }
static int isn(uint32_t v) { return (v & 0x7FFFFFFF) > 0x7F800000; }
static const uint32_t edge[] = { 0, 0x80000000, 1, 0x80000001, 0x007FFFFF, 0x00800000, 0x00800001, 0x3F800000, 0xBF800000, 0x3F800001,
    0x3F7FFFFF, 0x7F7FFFFF, 0xFF7FFFFF, 0x7F800000, 0xFF800000, 0x7FC00000, 0x33800000, 0x34000000, 0x4B800000, 0x20000000, 0x1F800000, 0x5F000000 };
#define NE (sizeof edge / sizeof *edge)
static long long n, bad, twice;
static void one(const float* a, const float* c, const float* b)
{
    for (int k = 0; k < 2; k++) {
        float d[4], h[4];
        if (k) ppu_vfnms4(d, a, c, b); else ppu_vfma4(d, a, c, b);
        hw(h, a, c, b, k);
        for (int i = 0; i < 4; i++) {
            volatile float p = a[i] * c[i]; volatile float old = k ? b[i] - p : p + b[i];
            n++; twice += bf(old) != bf(h[i]) && !isn(bf(h[i]));
            if (bf(d[i]) == bf(h[i]) || (isn(bf(d[i])) && isn(bf(h[i])))) continue;
            if (bad++ < 10) printf("a %08X c %08X b %08X op %d: %08X, hardware %08X\n", bf(a[i]), bf(c[i]), bf(b[i]), k, bf(d[i]), bf(h[i]));
        }
    }
}
int main(void)
{
    int id[4]; __cpuid(id, 1);
    if (!(id[2] >> 12 & 1)) { puts("this CPU has no FMA instruction: nothing to compare with"); return 2; }
    for (unsigned i = 0; i < NE; i++) for (unsigned j = 0; j < NE; j++) for (unsigned k = 0; k < NE; k++) {
        float a[4], c[4], b[4];
        for (int l = 0; l < 4; l++) { a[l] = fb(edge[i]); c[l] = fb(edge[(j + l) % NE]); b[l] = fb(edge[(k + 3 * l) % NE]); }
        one(a, c, b);
    }
    for (long long t = 0; t < 40000000; t++) {
        float a[4], c[4], b[4]; const int mode = (int)(t & 7);
        for (int l = 0; l < 4; l++) {
            uint32_t x = rnd(), y = rnd(), z = rnd();
            if (mode >= 1 && mode <= 4) {                       /* near each other in size, few bits set: halfway cases */
                const uint32_t m = mode >= 3 ? 0xFFFFF000u : 0xFFFFFFFFu;
                x = (x & 0x807FFFFF & (m | 0x80000000)) | (120 + rnd() % 14) << 23; y = (y & 0x807FFFFF & (m | 0x80000000)) | (120 + rnd() % 14) << 23;
                z = (z & 0x807FFFFF) | (mode & 1 ? 100 + rnd() % 60 : 120 + rnd() % 14) << 23;
            } else if (mode == 5) {                             /* results around the smallest normal float */
                x = (x & 0x807FFFFF) | (60 + rnd() % 8) << 23; y = (y & 0x807FFFFF) | (50 + rnd() % 20) << 23; z = (z & 0x807FFFFF) | (rnd() % 4) << 23;
            } else if (mode == 6) {                             /* cancellation: b is about -a*c */
                x = (x & 0x807FFFFF) | (120 + rnd() % 14) << 23; y = (y & 0x807FFFFF) | (120 + rnd() % 14) << 23; z = bf(-(fb(x) * fb(y))) + rnd() % 3 - 1;
            }
            a[l] = fb(x); c[l] = fb(y); b[l] = fb(z);
        }
        one(a, c, b);
    }
    printf("%lld results, %lld different from the hardware instruction (rounding twice: %lld)\n", n, bad, twice);
    long long n1 = 0, bad1 = 0;
    for (int t = 0; t < 20000000; t++) {
        uint64_t x = (uint64_t)rnd() << 32 | rnd(), y = (uint64_t)rnd() << 32 | rnd(), z = (uint64_t)rnd() << 32 | rnd();
        const uint64_t M = 0x800FFFFFFFFFFFFFull;
        if (t & 1) { x = (x & M) | (uint64_t)(1000 + rnd() % 50) << 52; y = (y & M) | (uint64_t)(1000 + rnd() % 50) << 52; z = (z & M) | (uint64_t)(980 + rnd() % 90) << 52; }
        if (t & 2) { x &= ~0x1FFFFFFFull; y &= ~0x1FFFFFFFull; }
        if ((t & 5) == 5) z = bd(-(db(x) * db(y)));
        const double r = ppu_fma1(db(x), db(y), db(z)), h = hw1(db(x), db(y), db(z));
        n1++; bad1 += bd(r) != bd(h) && !(r != r && h != h);
    }
    printf("%lld scalar results, %lld different\n", n1, bad1); bad += bad1;
    { volatile double sink; double q = 1.0; volatile double vk = 0.999, vm = 0.001; const double k = vk, m = vm; LARGE_INTEGER f, p, e; QueryPerformanceFrequency(&f);
      for (int w = 0; w < 2; w++) { QueryPerformanceCounter(&p); q = 1.0;
        for (int i = 0; i < 50000000; i++) q = w ? fma(q, k, m) : ppu_fma1(q, k, m);
        QueryPerformanceCounter(&e); sink = q; (void)sink;
        printf("%s: %.2f ns\n", w ? "fma" : "ppu_fma1", (e.QuadPart - p.QuadPart) * 1e9 / f.QuadPart / 50000000.0); } }
    /* cost */
    static float A[1024][4], B[1024][4], C[1024][4], D[1024][4];
    for (int i = 0; i < 1024; i++) for (int l = 0; l < 4; l++) { A[i][l] = (rnd() % 20000 - 10000) / 37.0f; B[i][l] = (rnd() % 20000 - 10000) / 3.0f; C[i][l] = (rnd() % 20000 - 10000) / 7000.0f; }
    for (int w = 0; w < 3; w++) {
        LARGE_INTEGER f, p, q; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&p);
        for (int r = 0; r < 20000; r++) for (int i = 0; i < 1024; i++) {
            if (w == 0) for (int l = 0; l < 4; l++) D[i][l] = A[i][l] * C[i][l] + B[i][l];
            else if (w == 1) ppu_vfma4(D[i], A[i], C[i], B[i]);
            else _mm_storeu_ps(D[i], ppu_vfma4_slow(_mm_loadu_ps(A[i]), _mm_loadu_ps(C[i]), _mm_loadu_ps(B[i])));
            __asm__ volatile("" : : "r"(A), "r"(B), "r"(C), "r"(D) : "memory");
        }
        QueryPerformanceCounter(&q);
        printf("%s: %.2f ns for four\n", w == 0 ? "rounding twice" : w == 1 ? "ppu_vfma4" : "fmaf", (q.QuadPart - p.QuadPart) * 1e9 / f.QuadPart / (20000.0 * 1024));
    }
    return bad != 0;
}
