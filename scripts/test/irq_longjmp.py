"""The way back from an SPU interrupt (SPU_IRQ_LJ, spu_drain.c): longjmp with and without Windows' stack unwinding.

Takes spu_irq_lj_plain() out of the runtime's source. A loop keeps integers and floats in registers that a call must
preserve, calls down to a random depth through functions that overwrite those registers, and jumps back. The loop's
values must be the same both ways. Prints what one way back costs.

    .venv\\Scripts\\python scripts\\test\\irq_longjmp.py        (PS3RECOMP_DIR as for a build)
"""
import os, subprocess, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
RT = Path(os.environ.get("PS3RECOMP_DIR") or ROOT / "scratch/runtime")
s = (RT / "runtime/spu/spu_drain.c").read_text(encoding="utf-8", errors="replace").replace("\r\n", "\n")
a = s.index("#if defined(_WIN64) && defined(_M_X64)\nextern volatile int g_ps3_ab;")
b = s.index("#endif\n", a) + 7
TEST = """
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <intrin.h>
volatile int g_ps3_ab = 0;
/*CODE*/
static uint32_t rnd(void) { static uint64_t x = 88172645463325252ull; x ^= x << 13; x ^= x >> 7; x ^= x << 17; return (uint32_t)(x >> 16); }
typedef struct { jmp_buf env; unsigned long long t; double sink; } frame;
static __declspec(noinline) double down(frame* f, int depth, double a, double b, uint64_t p, uint64_t q)
{
    volatile char pad[200]; pad[depth & 127] = (char)depth;              /* its own stack, registers of its own */
    double c = a * 1.5 + b, d = b - a, e = a * b; uint64_t r = p * 31 + q, s = p ^ (q << 7);
    if (depth == 0) { f->t = __rdtsc(); longjmp(f->env, 1); }
    const double g = down(f, depth - 1, c, d, r, s);
    return g + c * d + e + (double)(r ^ s) + pad[depth & 127];
}
static __declspec(noinline) uint64_t loop(uint64_t seed, int n, int* ok, unsigned long long* cyc)
{
    uint64_t a = seed, b = seed * 3, c = seed * 7; double x = (double)(seed & 1023), y = x * 0.5, z = x + 3;
    for (int i = 0; i < n; i++) {
        frame f; const uint64_t a0 = a + 1, b0 = b ^ a, c0 = c + b; const double x0 = x + 1, y0 = y + x * 0.25, z0 = z - y;
        volatile uint64_t va = a0, vb = b0, vc = c0; volatile double vx = x0, vy = y0, vz = z0;
        if (setjmp(f.env) == 0) {
            spu_irq_lj_plain(f.env);
            f.sink = down(&f, (int)(rnd() % 24), x0, y0, a0, b0);
            *ok = 0;                                                     /* never comes back this way */
        } else *cyc += __rdtsc() - f.t;
        if (a0 != va || b0 != vb || c0 != vc || x0 != vx || y0 != vy || z0 != vz) *ok = 0;
        a = a0; b = b0; c = c0; x = x0; y = y0 > 1e6 ? 1 : y0; z = z0 < -1e6 ? 1 : z0;
    }
    return a ^ b ^ c ^ (uint64_t)(int64_t)x ^ (uint64_t)(int64_t)y;
}
int main(void)
{
    enum { N = 20000 };
    int ok = 1; unsigned long long cy[2] = { 0, 0 }; uint64_t r[2];
    for (int m = 0; m < 2; m++) { g_ps3_ab = m; r[m] = loop(12345, N, &ok, &cy[m]); }
    printf("way back: %llu cycles with unwinding, %llu without; %d of each\\n", cy[0] / N, cy[1] / N, N);
    ok = ok && r[0] == r[1] && cy[1] * 4 < cy[0];
    printf("irq_longjmp: %s\\n", ok ? "PASS" : "FAIL");
    return !ok;
}
"""
with tempfile.TemporaryDirectory() as d:
    c, e = Path(d) / "t.c", Path(d) / "t.exe"
    c.write_text(TEST.replace("/*CODE*/", s[a:b]), encoding="utf-8")
    clang = os.environ.get("CLANG_CL") or r"C:\Program Files\LLVM\bin\clang-cl.exe"
    r = subprocess.run([clang, "/nologo", "/O2", "/std:c11", "/D_CRT_SECURE_NO_WARNINGS", "-w", str(c), f"/Fe{e}", f"/Fo{d}\\"],
                       capture_output=True, text=True, env={**os.environ, "SPU_IRQ_LJ": "3"})
    if r.returncode:
        print(r.stdout[-3000:], r.stderr[-3000:]); sys.exit(1)
    sys.exit(subprocess.run([str(e)], env={**os.environ, "SPU_IRQ_LJ": "3"}).returncode)
