/* The scalar floating point of the rewritten game code (runtime/ppu/ppu_fp.h) against the lifter's own helpers, bit
 * for bit: every pair of special values, then random ones. No game data. */
#include <math.h>
#include <stdio.h>
#include <windows.h>
#include "ppu_fp.h"

/* What tools/ppu_lifter.py writes into every file, renamed; ppu_fp.py checks that the lifter still writes this. */
/* LIFTER */

static uint64_t s = 0x9E3779B97F4A7C15ull;
static uint64_t rnd(void) { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return s; }
static double db(uint64_t v) { double f; memcpy(&f, &v, 8); return f; }
static uint64_t bd(double f) { uint64_t v; memcpy(&v, &f, 8); return v; }
static const uint64_t edge[] = {
    0, 1, 0x000FFFFFFFFFFFFF, 0x0010000000000000, 0x3FF0000000000000, 0x3FF0000000000001, 0x3FEFFFFFFFFFFFFF, 0x3FF8000000000000,
    0x3FF0000010000000 /* halfway between two floats */, 0x3FF0000030000000, 0x3FF0000010000001, 0x3FF000000FFFFFFF,
    0x47EFFFFFE0000000 /* the largest float */, 0x47EFFFFFF0000000, 0x47EFFFFFEFFFFFFF, 0x47F0000000000000, 0x7FEFFFFFFFFFFFFF,
    0x3810000000000000 /* the smallest normal float */, 0x380FFFFFFFFFFFFF, 0x380FFFFFE0000000, 0x36A0000000000000 /* the smallest float */,
    0x3690000000000000, 0x3690000000000001, 0x36B8000000000000, 0x37F0000000000000, 0x7FF0000000000000,
    0x7FF8000000000000, 0x7FF0000000000001 /* NaNs that signal */, 0x7FF4000000000000, 0x7FF7FFFFFFFFFFFF, 0x7FF8000000000001,
    0x7FFFFFFFFFFFFFFF, 0x7FFFFFFFE0000000, 0x7FF0000020000000 };
#define NE (2 * sizeof edge / sizeof *edge)
static double ed(unsigned i) { return db(edge[i >> 1] | (uint64_t)(i & 1) << 63); }
static double val(void)
{
    const uint64_t r = rnd(), k = rnd() >> 60;
    if (k < 6) return (double)(float)db((r & 0x800FFFFFE0000000ull) | (uint64_t)(1023 - 40 + (rnd() >> 57) % 80) << 52);   /* a game's floats */
    if (k < 9) return db((r & 0x800FFFFFE0000000ull) | (uint64_t)(1023 - 150 + (rnd() >> 57) % 60) << 52);                  /* around the smallest floats */
    if (k < 11) return db((r & 0x800FFFFFFFFFFFFFull) | (uint64_t)(1023 - 2 + (rnd() >> 62)) << 52);
    if (k < 13) return db(r);
    return ed((unsigned)(rnd() >> 40) % NE);
}
static long long n, bad;
#define SAME(what, x, y) do { const uint64_t p_ = bd(x), q_ = bd(y); n++; \
    if (p_ != q_ && bad++ < 12) printf("%s a %016llX b %016llX c %016llX: %016llX, the lifter's %016llX\n", what, bd(a), bd(b), bd(c), p_, q_); } while (0)
static void one(double a, double b, double c)
{
#define OP(o) SAME(#o, ppu_f##o(a, b), old_f##o(a, b)); SAME(#o "s", ppu_f##o##s(a, b), old_fp_single(old_f##o(a, b)))
    OP(add); OP(sub); OP(mul); OP(div);
    for (int k = 0; k < 4; k++) {
        SAME("fmadd", ppu_fmadd_core(a, c, b, k & 1, k >> 1), old_fmadd_core(a, c, b, k & 1, k >> 1));
        SAME("fmadds", ppu_fmadd_cores(a, c, b, k & 1, k >> 1), old_fp_single(old_fmadd_core(a, c, b, k & 1, k >> 1)));
    }
    SAME("frsp", ppu_frsp(a), old_frsp(a));
}
/* A chain as the game has them, both operands straight from floats: here the compiler may do the whole step in single. */
static __declspec(noinline) double chain_new(float x, float y, float z)
{ return ppu_fadds(ppu_fmuls((double)x, (double)y), ppu_fdivs((double)z, (double)y)); }
static __declspec(noinline) double chain_old(float x, float y, float z)
{ return old_fp_single(old_fadd(old_fp_single(old_fmul((double)x, (double)y)), old_fp_single(old_fdiv((double)z, (double)y)))); }

int main(void)
{
    for (unsigned i = 0; i < NE; i++) for (unsigned j = 0; j < NE; j++) for (unsigned k = 0; k < NE; k++) one(ed(i), ed(j), ed(k));
    for (int t = 0; t < 12000000; t++) one(val(), val(), val());
    for (int t = 0; t < 40000000; t++) {
        uint32_t u[3]; float f[3];
        const uint64_t r = rnd(), q = rnd();
        u[0] = (uint32_t)r; u[1] = (uint32_t)(r >> 32); u[2] = (uint32_t)q;
        if (q >> 63) for (int i = 0; i < 3; i++) u[i] = (u[i] & 0x807FFFFF) | (uint32_t)(q >> (34 + 5 * i) & 31) << 23;   /* tiny ones */
        memcpy(f, u, sizeof f);
        const double a = f[0], b = f[1], c = f[2];
        SAME("chain", chain_new(f[0], f[1], f[2]), chain_old(f[0], f[1], f[2]));
    }
    printf("%lld results, %lld different from the lifter's\n", n, bad);
    if (n < 100000000 || bad) return 1;
    volatile double va = 1.0009765625, vb = 0.99951171875;
    LARGE_INTEGER f, p, e; QueryPerformanceFrequency(&f);
    for (int w = 0; w < 2; w++) {
        double q = 1.5, a = va, b = vb;
        QueryPerformanceCounter(&p);
        for (int i = 0; i < 50000000; i++)
            q = w ? old_fp_single(old_fadd(old_fp_single(old_fmul(q, b)), a)) : ppu_fadds(ppu_fmuls(q, b), a);
        QueryPerformanceCounter(&e); va = q;
        printf("%s: %.2f ns for a multiply and an add\n", w ? "the lifter's" : "ppu_fp.h", (e.QuadPart - p.QuadPart) * 1e9 / f.QuadPart / 50000000.0);
    }
    return 0;
}
