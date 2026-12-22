#!/usr/bin/env python3
r"""Offline bit-exact differential + cycle benchmark for src/gt5p_native_w4_unpack.c
against lifted b0196FF40 0x9500 on all 96 real Monza captures in D:\pt5-geom104\unpackcap.
"""
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
RT = Path(os.environ.get("PS3RECOMP_DIR", "D:/pt5-release/rt-perf"))
LIFT = Path("D:/pt5-release/0.5.1-rc-104-gen/src/generated/spu_lifted/b0196FF40/spu_recomp.c")
CAP_DIR = Path("D:/pt5-geom104/unpackcap")


def extract_9500_loop():
    src = LIFT.read_text()
    m = re.search(r"^void gt5p_b0196FF40_spu_func_00009500\(spu_context\* ctx\) \{\n(.*?)\n\}", src, re.M | re.S)
    lines = m.group(1).splitlines()
    start = next(i for i, l in enumerate(lines) if "spu_csflt" in l)
    end = next(i for i, l in enumerate(lines) if "case 0x9500u:" in l)
    return "\n".join(lines[start:end])


def main():
    body = extract_9500_loop()
    harness = f"""
#define _CRT_SECURE_NO_WARNINGS
#define SPU_LS_NO_PROBES 1
#define SPU_CODEGEN_HELPERS 1
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <intrin.h>
#include "spu_context.h"
#include "spu_helpers.h"

/* Stub spu_ib_direct_ok globals for offline test */
int g_spu_ib_direct = 1;
volatile int g_spu_fast = 1;
volatile int g_yz_lockstep_on = 0;
volatile int g_spu_tlc_fast = 1;
unsigned g_spu_stack_reset_n = 0;
volatile unsigned g_spu_gate = 1; /* the separate tests run */
void* volatile g_pm_flow_ctx = NULL;
volatile int g_spu_task_any = 0;
SPU_THREAD_LOCAL uint32_t g_spu_recent[256];
SPU_THREAD_LOCAL uint32_t g_spu_recent_n;
int spu_ib_direct_init(void) {{ return 1; }}

extern int gt5p_native_w4_9500(spu_context* ctx);

__attribute__((noinline))
static void lifted_9500_step(spu_context* ctx) {{
{body}
}}

__attribute__((noinline))
static void lifted_9500_loop(spu_context* ctx) {{
    do {{
        lifted_9500_step(ctx);
    }} while (ctx->gpr[31]._u32[0] != 0 && (ctx->gpr[23]._u32[0] & 0x3FFFCu) == 0x9500u);
}}

static int load_cap(const char* path, spu_context* ctx) {{
    FILE* f = fopen(path, "rb");
    if (!f) return 0;
    char hdr[24];
    if (fread(hdr, 1, 24, f) != 24 || memcmp(hdr, "SPUCAP1", 7) != 0) {{ fclose(f); return 0; }}
    memset(ctx, 0, sizeof(*ctx));
    ctx->ls = ctx->ls_store;
    if (fread(ctx->gpr, 1, 2048, f) != 2048 || fread(ctx->ls, 1, 262144, f) != 262144) {{ fclose(f); return 0; }}
    fclose(f);
    ctx->resident_code[0].image_id = 1;
    ctx->resident_code[0].lsa = 0x4000;
    ctx->resident_code[0].size = 0x20000;
    return 1;
}}

int main(void) {{
    _putenv("GT5P_NATIVE_W4_UNPACK=1");
    static spu_context orig, a, b;
    int total = 0, handled = 0, bad = 0;
    uint64_t t_lift = 0, t_nat = 0;
    for (int i = 0; i < 96; i++) {{
        char path[260];
        snprintf(path, sizeof(path), "D:/pt5-geom104/unpackcap/9500-%03d.bin", i);
        if (!load_cap(path, &orig)) continue;
        total++;
        a = orig; a.ls = a.ls_store;
        b = orig; b.ls = b.ls_store;
        int ok = gt5p_native_w4_9500(&b);
        if (!ok) continue;
        handled++;
        lifted_9500_loop(&a);
        int dg = memcmp(a.gpr, b.gpr, sizeof(a.gpr)) != 0;
        int dl = memcmp(a.ls, b.ls, SPU_LS_SIZE) != 0;
        if (dg || dl) {{
            bad++;
            printf("MISMATCH cap %03d: dg=%d dl=%d\\n", i, dg, dl);
            if (dg) {{
                for (int r = 0; r < 128; r++) {{
                    if (memcmp(&a.gpr[r], &b.gpr[r], 16) != 0) {{
                        printf("  r%d lift=%08x %08x %08x %08x nat=%08x %08x %08x %08x\\n", r,
                            a.gpr[r]._u32[0], a.gpr[r]._u32[1], a.gpr[r]._u32[2], a.gpr[r]._u32[3],
                            b.gpr[r]._u32[0], b.gpr[r]._u32[1], b.gpr[r]._u32[2], b.gpr[r]._u32[3]);
                    }}
                }}
            }}
            break;
        }}
        /* Benchmark 40 repeats */
        for (int rep = 0; rep < 40; rep++) {{
            a = orig; a.ls = a.ls_store;
            uint64_t t0 = __rdtsc();
            lifted_9500_loop(&a);
            t_lift += __rdtsc() - t0;
            b = orig; b.ls = b.ls_store;
            uint64_t t1 = __rdtsc();
            gt5p_native_w4_9500(&b);
            t_nat += __rdtsc() - t1;
        }}
    }}
    printf("0x9500: total=%d handled=%d bad=%d  lift=%.1f cyc/call  native=%.1f cyc/call  speedup=%.2fx\\n",
        total, handled, bad,
        handled ? (double)t_lift / (handled * 40) : 0.0,
        handled ? (double)t_nat / (handled * 40) : 0.0,
        t_nat ? (double)t_lift / (double)t_nat : 0.0);
    return (bad == 0 && handled > 0) ? 0 : 1;
}}
"""
    cc = r"C:\Program Files\LLVM\bin\clang-cl.exe"
    with tempfile.TemporaryDirectory() as td:
        hpath = Path(td) / "test_nw4u.c"
        epath = Path(td) / "test_nw4u.exe"
        hpath.write_text(harness)
        cmd = [
            cc, "/O2", "/clang:-msse4.1", "/D_CRT_SECURE_NO_WARNINGS",
            "/DSPU_LS_NO_PROBES", "/DSPU_CODEGEN_HELPERS",
            f"/I{RT / 'runtime/spu'}", f"/I{RT / 'include'}",
            str(hpath), str(ROOT / "src/gt5p_native_w4_unpack.c"),
            f"/Fe:{epath}",
        ]
        r = subprocess.run(cmd, capture_output=True, text=True)
        if r.returncode != 0:
            print(r.stdout + r.stderr)
            sys.exit(r.returncode)
        r2 = subprocess.run([str(epath)], capture_output=True, text=True)
        print(r2.stdout + r2.stderr, end="")
        sys.exit(r2.returncode)


if __name__ == "__main__":
    main()
