"""The decoded save and restore runs (SPU_SMC_RUNS, spu_channels.c) against one instruction at a time.

Takes smc_decode() and smc_run_at() out of the runtime's source and runs them on random local stores with random
runs of stqa, lqa, stqr and lqr, some of which store into the run itself. Registers and the whole local store must
come out the same, also when the same run is met again with changed bytes.

    .venv\\Scripts\\python scripts\\test\\smc_runs.py        (PS3RECOMP_DIR as for a build)
"""
import os, subprocess, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
RT = Path(os.environ.get("PS3RECOMP_DIR") or ROOT / "scratch/runtime")
s = (RT / "runtime/spu/spu_channels.c").read_text(encoding="utf-8", errors="replace").replace("\r\n", "\n")
a = s.index("#define SMC_RUN_MAX")
b = s.index("static int spu_smc_microstep(spu_context* ctx)\n{")
TEST = """
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "spu_context.h"
volatile int g_ps3_ab = -1;
/*CODE*/
static uint32_t rnd(void) { static uint64_t x = 88172645463325252ull; x ^= x << 13; x ^= x >> 7; x ^= x << 17; return (uint32_t)(x >> 16); }
static uint32_t op(uint32_t pc, uint32_t near_pc)
{
    static const uint32_t k[4] = { 0x041, 0x061, 0x047, 0x067 };
    const uint32_t o = k[rnd() & 3];
    uint32_t t = rnd() % 400 == 0 ? near_pc + (rnd() % 1200 & ~3u) : (rnd() & 0x3FFF0u);     /* now and then into the run */
    if ((o & 7) == 7) t = (t - pc);
    return o << 23 | ((t >> 2) & 0xFFFF) << 7 | (rnd() & 127);
}
static void put(uint8_t* p, uint32_t w) { p[0] = w >> 24; p[1] = w >> 16; p[2] = w >> 8; p[3] = w; }
int main(void)
{
    spu_context* x = calloc(1, sizeof *x), *y = calloc(1, sizeof *y);
    x->ls = x->ls_store; y->ls = y->ls_store;
    long done = 0, runs = 0;
    for (int t = 0; t < 30000; t++) {
        if (t % 500 == 0) for (uint32_t i = 0; i < SPU_LS_SIZE; i += 4) put(x->ls + i, rnd());
        for (int r = 0; r < 128; r++) for (int i = 0; i < 4; i++) x->gpr[r]._u32[i] = rnd();
        const uint32_t pc = 0x3FC00u - (rnd() % 6) * 0x400u, n = 4 + rnd() % 150;
        if (rnd() % 3) for (uint32_t i = 0; i < n; i++) put(x->ls + pc + i * 4, op(pc + i * 4, pc));     /* else: what stands there */
        if (rnd() % 3 == 0) put(x->ls + pc + n * 4, 0x35000000u);                                        /* bi */
        memcpy(y->ls_store, x->ls_store, SPU_LS_SIZE); memcpy(y->gpr, x->gpr, sizeof x->gpr);
        const uint32_t k = smc_run_at(x, pc);
        for (uint32_t i = 0; i < k; i++) {
            uint32_t a; uint8_t rt, load;
            if (!smc_decode(pc + i * 4, y->ls + pc + i * 4, &a, &rt, &load)) { printf("FAIL: %u of %u is no store or load\\n", i, k); return 1; }
            if (load) y->gpr[rt] = spu_ls_read128(y, a); else spu_ls_write128(y, a, y->gpr[rt]);
        }
        if (memcmp(x->ls_store, y->ls_store, SPU_LS_SIZE) || memcmp(x->gpr, y->gpr, sizeof x->gpr)) { printf("FAIL: try %d, %u instructions\\n", t, k); return 1; }
        done += k; runs += k != 0;
    }
    printf("PASS: %ld runs, %ld instructions, the same registers and local store\\n", runs, done);
    return runs < 1000;
}
"""
with tempfile.TemporaryDirectory() as d:
    c, e = Path(d) / "t.c", Path(d) / "t.exe"
    c.write_text(TEST.replace("/*CODE*/", s[a:b]), encoding="utf-8")
    clang = os.environ.get("CLANG_CL") or r"C:\Program Files\LLVM\bin\clang-cl.exe"
    r = subprocess.run([clang, "/nologo", "/O2", "/std:c11", "-msse4.1", "/D_CRT_SECURE_NO_WARNINGS", "/DSPU_LS_NO_PROBES", "-w",
                        f"/I{RT / 'runtime/spu'}", f"/I{RT / 'include'}", str(c), f"/Fe{e}", f"/Fo{d}\\"], capture_output=True, text=True)
    if r.returncode:
        print(r.stdout[-3000:], r.stderr[-3000:]); sys.exit(1)
    sys.exit(subprocess.run([str(e)]).returncode)
