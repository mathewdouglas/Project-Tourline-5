"""rsx_fp_collect_constants_to (sixteen bytes at a time, runs for every draw)
against rsx_fp_collect_constants (word by word): return value, constants and
the count of non-finite ones, on random fragment programs. No game data.
"""
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts" / "diag"))
from clang_env import env_vc, find_clang_cl  # noqa: E402

RUNTIME = Path(os.environ.get("PS3RECOMP_DIR", ROOT.parent / "ps3recomp-tourline5")).resolve()

SOURCE = r"""
#include "rsx_fp_decompiler.c"
static unsigned long long g_x = 88172645463325252ull;
static u32 rnd(void) { g_x ^= g_x << 13; g_x ^= g_x >> 7; g_x ^= g_x << 17; return (u32)(g_x >> 16); }
static void put(u8* p, u32 v) { p[0] = (u8)(v >> 8); p[1] = (u8)v; p[2] = (u8)(v >> 24); p[3] = (u8)(v >> 16); }
static u32 constant(void) {
    static const u32 odd[] = { 0x7F800000u, 0xFF800000u, 0x7FC00000u, 0xFFFFFFFFu, 0x7F800001u, 0x7F7FFFFFu,
                               0x7F61B1E6u, 0x7F61B1E7u, 0xFF61B1E6u, 0xFF61B1E7u, 0x80000000u, 1u, 0x80000001u, 0u };
    return rnd() % 8 ? rnd() : odd[rnd() % (sizeof odd / 4)];
}
int main(void) {
    static u8 mem[65536 + 64]; static rsx_fp_constant_block want; static float got[2304][4];
    unsigned long long ended = 0, cut = 0, odd = 0, many = 0;
    for (int round = 0; round < 60000; round++) {
        u8* code = mem + rnd() % 16;
        const u32 slots = round % 500 ? rnd() % 128 + 1 : 4096;
        const u32 last = round % 500 ? rnd() % (slots + 8) : 4095;
        const int full = round % 1000 == 0;
        for (u32 i = 0, k = 0; i < slots; i++) {
            u32 w[4];
            if (k) { for (int c = 0; c < 4; c++) w[c] = constant(); k = 0; }
            else {
                for (int c = 0; c < 4; c++) w[c] = rnd();
                w[0] &= ~1u; if (i >= last) w[0] |= 1u;
                for (int c = 1; c < 4; c++) if ((w[c] & 3) == 2 && rnd() % 2) w[c] &= ~2u;
                if (full) w[1] = (w[1] & ~3u) | 2u;
                k = (w[1] & 3) == 2 || (w[2] & 3) == 2 || (w[3] & 3) == 2;
            }
            for (int c = 0; c < 4; c++) put(code + i * 16 + c * 4, w[c]);
        }
        const u32 bytes = slots * 16 - (rnd() % 4 ? 0 : rnd() % 16);
        const u32 cap = rnd() % 3 ? 2304 : rnd() % 20;
        const unsigned long long n0 = g_rsx_fp_nonfinite_constants;
        const int a = rsx_fp_collect_constants(code, bytes, &want);
        const unsigned long long n1 = g_rsx_fp_nonfinite_constants;
        memset(got, 0xCD, sizeof got);
        const int b = rsx_fp_collect_constants_to(code, bytes, got, cap);
        const unsigned long long n2 = g_rsx_fp_nonfinite_constants;
        const u32 n = want.count < cap ? want.count : cap;
        if (a != b || memcmp(got, want.values, n * 16u) || (n < 2304 && *(u32*)got[n] != 0xCDCDCDCDu) ||
            (cap == 2304 && n1 - n0 != n2 - n1)) {
            printf("round %d: %d and %d, %u constants, cap %u\n", round, a, b, want.count, cap); return 1; }
        if (a >= 0) ended++; else cut++;
        odd += n1 - n0; many += want.count == RSX_FP_MAX_INLINE_CONSTANTS;
    }
    printf("%llu programs with an end, %llu without, %llu non-finite constants, %llu with the most constants\n", ended, cut, odd, many);
    return !(ended && cut && odd && many);
}
"""


def main():
    folder = Path(tempfile.mkdtemp(prefix="fp-constants-", dir=ROOT / "scratch"))
    try:
        (folder / "t.c").write_text(SOURCE, encoding="utf-8")
        subprocess.run([find_clang_cl(), "/nologo", "/O2", "/MD", "-w", f"/I{RUNTIME}/libs/video", f"/I{RUNTIME}/include",
                        f"/Fo{folder}/t.obj", f"/Fe{folder}/t.exe", str(folder / "t.c")], check=True, env=env_vc())
        if subprocess.run([str(folder / "t.exe")], timeout=120).returncode:
            raise SystemExit("FAIL")
    finally:
        shutil.rmtree(folder, ignore_errors=True)
    print("[PASS] the constants of a fragment program are the same both ways")


if __name__ == "__main__":
    main()
