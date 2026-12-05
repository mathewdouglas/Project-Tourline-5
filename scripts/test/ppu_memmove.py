"""Differential test of the native block copy (src/gt5p_ppu_native.cpp, gt5p_ppu_memmove)
against the lifted guest function it replaces (01.04 func_00D42090).

    .venv\\Scripts\\python scripts\\test\\ppu_memmove.py [--cases N] [--seed S]

The lifted function is taken from generated/ at test time (any ppu_native_patch hook
line removed) and compiled beside the native code against a simulated guest memory.
For every case both run on identical memory; the test checks:
  * where the native path accepts: all guest memory and r3 equal the lifted result;
  * where it declines (overlapping copies of 8+ bytes, ranges outside the inline span,
    SPU-coherent destination lines): it returns 0 and changes nothing.
Cases: every length 0-300 at all 16x16 source/destination alignments (non-overlapping),
short overlapping copies (0-7 bytes, which the native path reproduces), overlapping long
copies (must decline), random lengths up to 64 KB, span edges and coherent lines.
Nothing derived from the game is written outside scratch/.
"""
import argparse, os, re, subprocess, sys
from pathlib import Path

root = Path(__file__).resolve().parents[2]
ap = argparse.ArgumentParser()
ap.add_argument("--cases", type=int, default=20000)
ap.add_argument("--seed", type=int, default=1)
a = ap.parse_args()

gen = root / "generated"
src = None
for f in sorted(gen.glob("ppu_recomp_*.cpp")):
    t = f.read_text(encoding="latin-1")
    i = t.find("void func_00D42090(ppu_context* ctx) {")
    if i >= 0:
        j = t.find("\n}", i)
        src = t[i:j + 2]
        # the chunk's own helpers (ppc_rldicl, ...) precede its first function
        pro = t[:re.search(r"^void func_[0-9A-F]{8}\(ppu_context\* ctx\) \{", t, re.M).start()]
        pro = "\n".join(l for l in pro.splitlines() if "patch */" not in l)
        src = pro + "\n" + src
        break
if not src:
    sys.exit("func_00D42090 not found in generated/")
src = "\n".join(l for l in src.splitlines() if "/* ppu_native_patch */" not in l)
src = src.replace("void func_00D42090(ppu_context* ctx)", "static void lifted_memmove(ppu_context* ctx)")

out = root / "scratch" / "ppu_memmove_test"
out.mkdir(parents=True, exist_ok=True)
harness = r'''
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ppu_recomp.h"
#define GUEST 0x200000u            /* simulated guest memory: [0, 2 MB) */
extern "C" {
uint8_t* vm_base;
uint32_t g_vm_inline_span = GUEST - 0x10000u - 0x10000u;   /* plain span ends 64 KB below the top */
int g_spu_coh_armed = 0;
unsigned char g_spu_coh_bitmap[GUEST / 128 / 8];
uint8_t  vm_read8 (uint64_t a) { return vm_base[(uint32_t)a]; }
uint16_t vm_read16(uint64_t a) { uint16_t v; memcpy(&v, vm_base + (uint32_t)a, 2); return __builtin_bswap16(v); }
uint32_t vm_read32(uint64_t a) { uint32_t v; memcpy(&v, vm_base + (uint32_t)a, 4); return __builtin_bswap32(v); }
uint64_t vm_read64(uint64_t a) { uint64_t v; memcpy(&v, vm_base + (uint32_t)a, 8); return __builtin_bswap64(v); }
/* counts the out-of-line byte stores the native copy routes to a reserved line */
static long w8_calls; static uint32_t w8_lo = 0xFFFFFFFFu, w8_hi;
void vm_write8 (uint64_t a, uint8_t v)  { vm_base[(uint32_t)a] = v; w8_calls++;
    if ((uint32_t)a < w8_lo) w8_lo = (uint32_t)a; if ((uint32_t)a >= w8_hi) w8_hi = (uint32_t)a + 1; }
/* the native copy calls this before each destination line (built with GT5P_PPU_NATIVE_TEST):
 * arm_line is set as an SPU's GETLLAR would set it, at that moment */
static uint32_t arm_line = 0xFFFFFFFFu;
void gt5p_ppu_native_test_before_line(uint32_t line) {
    if (line == arm_line) { g_spu_coh_armed = 1; g_spu_coh_bitmap[line >> 3] |= (unsigned char)(1u << (line & 7)); } }
void vm_write16(uint64_t a, uint16_t v) { v = __builtin_bswap16(v); memcpy(vm_base + (uint32_t)a, &v, 2); }
void vm_write32(uint64_t a, uint32_t v) { v = __builtin_bswap32(v); memcpy(vm_base + (uint32_t)a, &v, 4); }
void vm_write64(uint64_t a, uint64_t v) { v = __builtin_bswap64(v); memcpy(vm_base + (uint32_t)a, &v, 8); }
int gt5p_ppu_memmove(void* ctx);
}
LIFTED
static uint64_t rng = SEED;
static uint32_t rnd() { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return (uint32_t)rng; }
static uint8_t *ref, *img;
static long ok, declined, fails;
static void fill() { for (uint32_t i = 0; i < GUEST; i++) img[i] = (uint8_t)rnd(); }
/* run one case: expect_native = 1 (must accept), 0 (must decline), -1 (either) */
static void one(uint32_t d, uint32_t s, uint64_t n, int expect_native, const char* what)
{
    static ppu_context c1, c2;
    memset(&c1, 0, sizeof c1);
    c1.gpr[3] = d | 0xFFFFFFFF00000000ull; c1.gpr[4] = s | 0xABCD000000000000ull; c1.gpr[5] = n;
    c2 = c1;
    memcpy(ref, img, GUEST);
    vm_base = ref; lifted_memmove(&c1);
    w8_calls = 0; w8_lo = 0xFFFFFFFFu; w8_hi = 0;   /* count only the native run's stores */
    vm_base = img;
    uint8_t* before = (uint8_t*)malloc(GUEST); memcpy(before, img, GUEST);
    int took = gt5p_ppu_memmove(&c2);
    if (!took) {
        if (memcmp(before, img, GUEST)) { fails++; printf("FAIL %s: declined but changed memory (d=%X s=%X n=%llu)\n", what, d, s, (unsigned long long)n); }
        else if (expect_native == 1) { fails++; printf("FAIL %s: declined (d=%X s=%X n=%llu)\n", what, d, s, (unsigned long long)n); }
        else declined++;
    } else {
        if (expect_native == 0) { fails++; printf("FAIL %s: accepted (d=%X s=%X n=%llu)\n", what, d, s, (unsigned long long)n); }
        else if (memcmp(ref, img, GUEST) || (uint32_t)c2.gpr[3] != (uint32_t)c1.gpr[3] || (c2.gpr[3] >> 32) != (c1.gpr[3] >> 32)) {
            fails++; printf("FAIL %s: differs (d=%X s=%X n=%llu) r3 %llX vs %llX\n", what, d, s, (unsigned long long)n,
                            (unsigned long long)c2.gpr[3], (unsigned long long)c1.gpr[3]);
        } else ok++;
    }
    memcpy(img, ref, GUEST);   /* continue from the lifted result */
    free(before);
}
int main()
{
    ref = (uint8_t*)malloc(GUEST); img = (uint8_t*)malloc(GUEST);
    fill();
    const uint32_t B = 0x40000;
    for (uint32_t n = 0; n <= 300; n++)
        for (uint32_t da = 0; da < 16; da++)
            for (uint32_t sa = 0; sa < 16; sa += (n > 64 ? 5 : 1))
                one(B + da, B + 0x8000 + sa, n, 1, "aligned grid");
    for (uint32_t n = 0; n <= 7; n++)
        for (int off = -8; off <= 8; off++)
            one(B + 0x100 + off, B + 0x100, n, 1, "short overlap");
    for (int k = 0; k < 400; k++) {
        uint32_t n = 8 + rnd() % 4000, s = B + rnd() % 0x10000, d = s + (int)(rnd() % (2 * n)) - (int)n;
        if (d == s) d++;
        one(d, s, n, (d < s + n && s < d + n) ? 0 : 1, "long overlap");
    }
    for (long k = 0; k < CASES; k++) {
        uint32_t n = (rnd() & 1) ? rnd() % 512 : rnd() % 65536;
        uint32_t s = 0x10000 + rnd() % (0x1A0000 - n), d = 0x10000 + rnd() % (0x1A0000 - n);
        const bool ov = n > 7 && d < s + n && s < d + n;
        one(d, s, n, ov ? 0 : 1, "random");
    }
    /* span edges: the plain span is [0x10000, 0x10000 + span) */
    const uint32_t top = 0x10000 + g_vm_inline_span;
    one(top - 64, B, 64, 1, "dst at span end");
    one(top - 63, B, 64, 0, "dst past span end");
    one(B, top - 32, 33, 0, "src past span end");
    one(0xFFF8, B, 16, 0, "dst below span");
    /* coherent destination lines */
    g_spu_coh_armed = 1; memset(g_spu_coh_bitmap, 0, sizeof g_spu_coh_bitmap);
    g_spu_coh_bitmap[(B + 0x1000) >> 10] |= 1u << (((B + 0x1000) >> 7) & 7);
    one(B + 0x1000 - 100, B + 0x4000, 101, 0, "dst touches a coherent line");
    one(B + 0x1000 - 100, B + 0x4000, 100, 1, "dst ends before a coherent line");
    one(B + 0x4000, B + 0x1000, 128, 1, "coherent line in the source only");
    /* a line reserved mid-copy, between two of the copy's line pieces: the bytes must
     * still match, and exactly that line's part must go through vm_write8 */
    for (int k = 0; k < 3; k++) {
        memset(g_spu_coh_bitmap, 0, sizeof g_spu_coh_bitmap); g_spu_coh_armed = 0;
        const uint32_t d = B + 0x6000 + 5 + k * 37, s = B + 0xC000 + 3, n = 1000;
        const uint32_t line = ((d + 300 + k * 128) >> 7);
        arm_line = line; w8_calls = 0; w8_lo = 0xFFFFFFFFu; w8_hi = 0;
        one(d, s, n, 1, "line reserved mid-copy");
        uint32_t lo = line << 7, hi = lo + 128; if (lo < d) lo = d; if (hi > d + n) hi = d + n;
        if (w8_calls != (long)(hi - lo) || w8_lo != lo || w8_hi != hi) {
            fails++; printf("FAIL mid-copy reservation: %ld byte stores through vm_write8 over [%X,%X), expected [%X,%X)\n",
                            w8_calls, w8_lo, w8_hi, lo, hi);
        } else ok++;
        arm_line = 0xFFFFFFFFu;
    }
    /* a short copy straddling two lines, the second reserved as the copy reaches it */
    {
        memset(g_spu_coh_bitmap, 0, sizeof g_spu_coh_bitmap); g_spu_coh_armed = 0;
        const uint32_t d = B + 0x7000 + 125, s = B + 0xD000;
        arm_line = (d + 6) >> 7; w8_calls = 0;
        one(d, s, 6, 1, "short copy, second line reserved");
        if (w8_calls != 3) { fails++; printf("FAIL short straddle: %ld vm_write8 stores, expected 3\n", w8_calls); } else ok++;
        arm_line = 0xFFFFFFFFu;
    }
    g_spu_coh_armed = 0;
    printf("%ld native and identical, %ld declined unchanged, %ld failures\n", ok, declined, fails);
    return fails ? 1 : 0;
}
'''
(out / "ppu_memmove_test.cpp").write_text(
    harness.replace("LIFTED", src).replace("SEED", f"{a.seed * 2654435761 + 88172645463325252}ull").replace("CASES", str(a.cases)),
    encoding="latin-1")
rtdir = Path(os.environ.get("PS3RECOMP_DIR", root.parent / "ps3recomp-tourline5")) / "runtime" / "ppu"
vc = r"C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"
cmd = (f'set "PATH=C:\\Program Files (x86)\\Microsoft Visual Studio\\Installer;%PATH%" && call "{vc}" >nul && '
       f'"C:\\Program Files\\LLVM\\bin\\clang-cl.exe" /nologo /O2 /EHsc /std:c++17 /D_CRT_SECURE_NO_WARNINGS '
       f'-Wno-everything /DGT5P_PPU_NATIVE_TEST /I"{gen}" /I"{rtdir}" "{out / "ppu_memmove_test.cpp"}" "{root / "src" / "gt5p_ppu_native.cpp"}" '
       f'/Fo"{out}\\\\" /Fe"{out / "ppu_memmove_test.exe"}"')
r = subprocess.run(cmd, shell=True, capture_output=True, text=True)
if r.returncode:
    print(r.stdout[-4000:], r.stderr[-4000:]); sys.exit("build failed")
r = subprocess.run([str(out / "ppu_memmove_test.exe")], capture_output=True, text=True)
print(r.stdout[-6000:])
sys.exit(r.returncode)
