#!/usr/bin/env python3
"""Offline differential parity & microbenchmark test for spu_w6_merge V2 + spu_selfloop V2.

Verifies 100% bit-exact register (all 128 GPRs) and Local Store (256 KiB) parity
and measures speedups on 4 real PGO-hottest SPU loops from 01.04 and 02.11:
  - b0173BF00 0x1C3A8 (01.04 W6 frustum cull, 918M PGO)
  - j18DE3719 0x05A0->0x05B0 (02.11 2-block FMA loop, 5.90B PGO)
  - jFE031AF6 0x3720 (01.04/02.11 audio FMA filter loop, 2.18B PGO)
  - b015F6780 0x4124 (02.11 CRT .bss zero-fill loop, 5.83B PGO)
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(ROOT / "scripts"))
import spu_w6_merge
import spu_selfloop

RT = Path(os.environ.get("PS3RECOMP_DIR", str(ROOT.parent / "ps3recomp-tourline5")))
R104 = Path(r"D:\pt5-release\060-b9ff2ac\rc-104\src\generated\spu_lifted")
R211 = Path(r"D:\pt5-release\060-b9ff2ac\rc-211\src\generated\spu_lifted")

HARNESS = r'''
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include "spu_context.h"

volatile int g_spu_chain_back = 1;
unsigned g_spu_stack_reset_n = 0;
volatile unsigned g_spu_gate = 1; /* the separate tests run */
SPU_THREAD_LOCAL void (*g_spu_trampoline_fn)(spu_context*) = NULL;
int g_spu_ib_direct = 1;
int g_spu_drain_disable = 0;
volatile int g_spu_fast = 1;
int g_spu_drain_ret_fast = 1;
volatile int g_yz_lockstep_on = 0;
volatile int g_spu_tlc_fast = 0;
void* volatile g_pm_flow_ctx = NULL;
volatile int g_spu_task_any = 0;
SPU_THREAD_LOCAL uint32_t g_spu_recent_n = 0;
SPU_THREAD_LOCAL uint32_t g_spu_recent[256];
int spu_ib_direct_init(void) { return 1; }
void spu_drain_call_impl(spu_context* ctx, uint32_t ret_pc) { (void)ctx; (void)ret_pc; }
void spu_indirect_branch(spu_context* ctx) { (void)ctx; }
void spu_stop(spu_context* ctx) { (void)ctx; }
void spu_halt(spu_context* ctx) { (void)ctx; }
void spu_wrch(spu_context* ctx, int ch, u128 v) { (void)ctx; (void)ch; (void)v; }
u128 spu_rdch(spu_context* ctx, int ch) { (void)ctx; (void)ch; u128 z = {{0}}; return z; }
u128 spu_rchcnt(spu_context* ctx, int ch) { (void)ctx; (void)ch; u128 z = {{0}}; return z; }
void spu_register_function(uint32_t img, uint32_t pc, void (*fn)(spu_context*)) { (void)img; (void)pc; (void)fn; }
void spu_drain_trampoline(spu_context* ctx, uint32_t ret_pc) { (void)ctx; (void)ret_pc; }
void spu_img_switch(spu_context* ctx, int32_t img) { (void)ctx; (void)img; }
void gt5p_chain_w6_push(spu_context* ctx) { (void)ctx; }
int gt5p_scene_gather_1105c(spu_context* ctx, int f) { (void)ctx; (void)f; return 0; }
int gt5p_scene_23340(spu_context* ctx, int f) { (void)ctx; (void)f; return 0; }

extern void gt5p_b0173BF00_spu_func_0001C3A8(spu_context* ctx);
extern void gt5p_j18DE3719_spu_func_000005A0(spu_context* ctx);
extern void gt5p_jFE031AF6_spu_func_00003720(spu_context* ctx);
extern void gt5p_b015F6780_spu_func_00004124(spu_context* ctx);

extern void ref_b0173BF00_0001C3A8(spu_context* ctx);
extern void ref_j18DE3719_000005A0(spu_context* ctx);
extern void ref_jFE031AF6_00003720(spu_context* ctx);
extern void ref_b015F6780_00004124(spu_context* ctx);

static uint32_t rng_s = 0x9E3779B9u;
static uint32_t rng(void) { uint32_t x = rng_s; x ^= x << 13; x ^= x >> 17; x ^= x << 5; return rng_s = x; }

static void copy_ctx(spu_context* dst, const spu_context* src) {
    *dst = *src;
    dst->ls = dst->ls_store;
}

static void init_ctx(spu_context* c) {
    memset(c, 0, sizeof(*c));
    c->ls = c->ls_store;
    for (int i = 0; i < 262144; i += 4) {
        float f = ((float)(int)(rng() & 0xFFFF) - 32768.0f) * 0.001f;
        uint32_t u; memcpy(&u, &f, 4);
        c->ls[i] = (uint8_t)(u >> 24); c->ls[i+1] = (uint8_t)(u >> 16);
        c->ls[i+2] = (uint8_t)(u >> 8); c->ls[i+3] = (uint8_t)u;
    }
    for (int r = 0; r < 128; r++)
        for (int k = 0; k < 4; k++)
            c->gpr[r]._f32[k] = ((float)(int)(rng() & 0xFFFF) - 32768.0f) * 0.001f;
    c->gpr[0]._u32[0] = 0x3FFFCu;
}

static int cmp_ctx(const char* name, const spu_context* a, const spu_context* b) {
    int errs = 0;
    for (int r = 0; r < 128; r++) {
        if (memcmp(&a->gpr[r], &b->gpr[r], 16) != 0) {
            if (errs++ < 4)
                printf("  MISMATCH %s r%d: ref=%08x,%08x,%08x,%08x got=%08x,%08x,%08x,%08x\n",
                       name, r,
                       a->gpr[r]._u32[0], a->gpr[r]._u32[1], a->gpr[r]._u32[2], a->gpr[r]._u32[3],
                       b->gpr[r]._u32[0], b->gpr[r]._u32[1], b->gpr[r]._u32[2], b->gpr[r]._u32[3]);
        }
    }
    if (memcmp(a->ls, b->ls, 262144) != 0) {
        for (int i = 0; i < 262144; i++) {
            if (a->ls[i] != b->ls[i]) {
                printf("  MISMATCH %s ls[0x%05x]: ref=%02x got=%02x\n", name, i, a->ls[i], b->ls[i]);
                errs++; break;
            }
        }
    }
    return errs;
}

static double bench(void (*fn)(spu_context*), const spu_context* init, int iters) {
    static spu_context work;
    LARGE_INTEGER fq, t0, t1; QueryPerformanceFrequency(&fq);
    copy_ctx(&work, init); fn(&work);
    copy_ctx(&work, init);
    QueryPerformanceCounter(&t0);
    for (int i = 0; i < iters; i++) {
        memcpy(work.gpr, init->gpr, sizeof(work.gpr));
        work.pc = init->pc;
        fn(&work);
    }
    QueryPerformanceCounter(&t1);
    return (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / fq.QuadPart;
}

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    static spu_context base, c_ref, c_new;
    int total_errs = 0;

    /* 1. b0173BF00 0x1C3A8: W6 frustum cull loop */
    init_ctx(&base);
    base.gpr[3]._u32[0] = 200;
    base.gpr[4]._u32[0] = 0x10000;
    base.gpr[5]._u32[0] = 0x20000;
    /* Make sure frustum cull doesn't early-exit on vertex 0 */
    memset(base.ls + 0x20000, 0, 64);
    copy_ctx(&c_ref, &base); copy_ctx(&c_new, &base);
    ref_b0173BF00_0001C3A8(&c_ref);
    gt5p_b0173BF00_spu_func_0001C3A8(&c_new);
    int e1 = cmp_ctx("b0173BF00:1C3A8", &c_ref, &c_new);
    double t1_ref = bench(ref_b0173BF00_0001C3A8, &base, 2000);
    double t1_new = bench(gt5p_b0173BF00_spu_func_0001C3A8, &base, 2000);
    printf("b0173BF00:1C3A8 (200 verts x2000): errs=%d | ref=%6.2fms new=%6.2fms (%.2fx)\n", e1, t1_ref, t1_new, t1_ref/t1_new);
    total_errs += e1;

    /* 2. j18DE3719 0x05A0->0x05B0: 02.11 5.90B FMA loop */
    init_ctx(&base);
    base.gpr[11]._u32[0] = 256;
    base.gpr[9]._u32[0] = 0x10000;
    base.gpr[10]._u32[0] = 0x14000;
    base.gpr[14]._u32[0] = 0x00010203u; base.gpr[14]._u32[1] = 0x00010203u;
    base.gpr[14]._u32[2] = 0x00010203u; base.gpr[14]._u32[3] = 0x00010203u;
    copy_ctx(&c_ref, &base); copy_ctx(&c_new, &base);
    ref_j18DE3719_000005A0(&c_ref);
    gt5p_j18DE3719_spu_func_000005A0(&c_new);
    int e2 = cmp_ctx("j18DE3719:05A0", &c_ref, &c_new);
    double t2_ref = bench(ref_j18DE3719_000005A0, &base, 2000);
    double t2_new = bench(gt5p_j18DE3719_spu_func_000005A0, &base, 2000);
    printf("j18DE3719:05A0  (256 iters x2000): errs=%d | ref=%6.2fms new=%6.2fms (%.2fx)\n", e2, t2_ref, t2_new, t2_ref/t2_new);
    total_errs += e2;

    /* 3. jFE031AF6 0x3720: 2.18B audio FMA filter loop */
    init_ctx(&base);
    base.gpr[10]._u32[0] = 256;
    base.gpr[8]._u32[0] = 0x10000;
    base.gpr[9]._u32[0] = 0x18000;
    base.gpr[12]._u32[0] = 0x04050607u; base.gpr[12]._u32[1] = 0x08090A0Bu;
    base.gpr[12]._u32[2] = 0x0C0D0E0Fu; base.gpr[12]._u32[3] = 0x10111213u;
    copy_ctx(&c_ref, &base); copy_ctx(&c_new, &base);
    ref_jFE031AF6_00003720(&c_ref);
    gt5p_jFE031AF6_spu_func_00003720(&c_new);
    int e3 = cmp_ctx("jFE031AF6:3720", &c_ref, &c_new);
    double t3_ref = bench(ref_jFE031AF6_00003720, &base, 2000);
    double t3_new = bench(gt5p_jFE031AF6_spu_func_00003720, &base, 2000);
    printf("jFE031AF6:3720  (256 iters x2000): errs=%d | ref=%6.2fms new=%6.2fms (%.2fx)\n", e3, t3_ref, t3_new, t3_ref/t3_new);
    total_errs += e3;

    /* 4. b015F6780 0x4124: 5.83B CRT .bss zero-fill loop */
    init_ctx(&base);
    base.gpr[3]._u32[0] = 0x273A0; base.gpr[3]._u32[1] = 0x1111; base.gpr[3]._u32[2] = 0x2222; base.gpr[3]._u32[3] = 0x3333;
    base.gpr[4]._u32[0] = 0x2C2D0; base.gpr[4]._u32[1] = 0x5555; base.gpr[4]._u32[2] = 0x2222; base.gpr[4]._u32[3] = 0x1000;
    memset(&base.gpr[5], 0, 16);
    base.gpr[126]._u32[0] = 0;
    copy_ctx(&c_ref, &base); copy_ctx(&c_new, &base);
    ref_b015F6780_00004124(&c_ref);
    gt5p_b015F6780_spu_func_00004124(&c_new);
    int e4 = cmp_ctx("b015F6780:4124(zero)", &c_ref, &c_new);
    double t4_ref = bench(ref_b015F6780_00004124, &base, 2000);
    double t4_new = bench(gt5p_b015F6780_spu_func_00004124, &base, 2000);
    printf("b015F6780:4124  (20KB zero x2000): errs=%d | ref=%6.2fms new=%6.2fms (%.2fx)\n", e4, t4_ref, t4_new, t4_ref/t4_new);
    total_errs += e4;

    /* 4b. Non-zero fill */
    base.gpr[5]._u32[0] = 0xDEADBEEFu; base.gpr[5]._u32[1] = 0x12345678u;
    copy_ctx(&c_ref, &base); copy_ctx(&c_new, &base);
    ref_b015F6780_00004124(&c_ref);
    gt5p_b015F6780_spu_func_00004124(&c_new);
    int e4b = cmp_ctx("b015F6780:4124(nz)", &c_ref, &c_new);
    printf("b015F6780:4124  (non-zero)       : errs=%d\n", e4b);
    total_errs += e4b;

    return total_errs ? 1 : 0;
}
'''


def get_fn(src: str, name: str) -> str:
    m = re.search(rf"^void {name}\(spu_context\* ctx\) \{{.*?\n\}}", src, re.M | re.S)
    if not m:
        raise RuntimeError(f"missing {name}")
    return m.group(0)


def main():
    with tempfile.TemporaryDirectory() as td:
        tmp = Path(td)
        sources = {
            "b0173BF00": R104 / "b0173BF00" / "spu_recomp.c.w6merge.orig",
            "j18DE3719": R211 / "j18DE3719" / "spu_recomp.c",
            "jFE031AF6": R104 / "jFE031AF6" / "spu_recomp.c",
            "b015F6780": R211 / "b015F6780" / "spu_recomp.c",
        }
        # Stub exit blocks in the INPUT before merging so both ref and patched stop at identical exits
        stubs = {
            "j18DE3719": ["000005CC"],
            "jFE031AF6": ["00003770"],
            "b015F6780": ["0000407C"],
        }
        orig_texts = {}
        for name, src_path in sources.items():
            d = tmp / name
            d.mkdir()
            txt = src_path.read_text(encoding="utf-8", errors="replace")
            for ex in stubs.get(name, []):
                txt = re.sub(
                    rf"^(void gt5p_{name}_spu_func_{ex}\(spu_context\* ctx\) \{{).*?(\n\}})",
                    r"\1\n        (void)ctx; return;\n}",
                    txt, flags=re.M | re.S,
                )
            orig_texts[name] = txt
            (d / "spu_recomp.c").write_text(txt, encoding="utf-8", newline="\n")
            hdr = src_path.parent / "spu_recomp.h"
            if hdr.exists():
                shutil.copy2(hdr, d / "spu_recomp.h")

        # Build untouched reference TU
        ref_lines = [
            '#include "spu_helpers.h"',
            '#include "spu_codegen_helpers.h"',
            'static void stop_fn(spu_context* ctx){(void)ctx;}',
        ]
        # 1. b0173BF00 1C3A8..1C454
        for pc in ("0001C3A8", "0001C3E0", "0001C450", "0001C454"):
            ref_lines.append(f"static void ref1_{pc}(spu_context* ctx);")
        for pc in ("0001C3A8", "0001C3E0", "0001C450", "0001C454"):
            b = get_fn(orig_texts["b0173BF00"], f"gt5p_b0173BF00_spu_func_{pc}")
            b = b.replace(f"void gt5p_b0173BF00_spu_func_{pc}", f"static void ref1_{pc}")
            b = re.sub(r"gt5p_b0173BF00_spu_func_(0001C3A8|0001C3E0|0001C450|0001C454)", r"ref1_\1", b)
            b = re.sub(r"gt5p_b0173BF00_spu_func_[0-9A-F]{8}", "stop_fn", b)
            ref_lines.append(b)
        ref_lines.append("void ref_b0173BF00_0001C3A8(spu_context* ctx){ ref1_0001C3A8(ctx); }")
        # 2. j18DE3719 05A0..05B0
        ref_lines.append("static void ref2_000005A0(spu_context* ctx); static void ref2_000005B0(spu_context* ctx);")
        for pc in ("000005A0", "000005B0"):
            b = get_fn(orig_texts["j18DE3719"], f"gt5p_j18DE3719_spu_func_{pc}")
            b = b.replace(f"void gt5p_j18DE3719_spu_func_{pc}", f"static void ref2_{pc}")
            b = re.sub(r"gt5p_j18DE3719_spu_func_(000005A0|000005B0)", r"ref2_\1", b)
            b = re.sub(r"gt5p_j18DE3719_spu_func_[0-9A-F]{8}", "stop_fn", b)
            ref_lines.append(b)
        ref_lines.append("void ref_j18DE3719_000005A0(spu_context* ctx){ ref2_000005A0(ctx); }")
        # 3. jFE031AF6 3720
        b = get_fn(orig_texts["jFE031AF6"], "gt5p_jFE031AF6_spu_func_00003720")
        b = b.replace("void gt5p_jFE031AF6_spu_func_00003720", "void ref_jFE031AF6_00003720")
        b = re.sub(r"gt5p_jFE031AF6_spu_func_[0-9A-F]{8}", "stop_fn", b)
        ref_lines.append(b)
        # 4. b015F6780 4124
        b = get_fn(orig_texts["b015F6780"], "gt5p_b015F6780_spu_func_00004124")
        b = b.replace("void gt5p_b015F6780_spu_func_00004124", "void ref_b015F6780_00004124")
        b = re.sub(r"gt5p_b015F6780_spu_func_[0-9A-F]{8}", "stop_fn", b)
        ref_lines.append(b)
        (tmp / "ref.c").write_text("\n".join(ref_lines), encoding="utf-8")
        (tmp / "harness.c").write_text(HARNESS, encoding="utf-8")

        # Run spu_w6_merge V2 + spu_selfloop V2
        for name in sources:
            spu_w6_merge.merge_file(tmp / name / "spu_recomp.c", "")
        spu_selfloop.patch_dir(tmp, "")

        # Compile and link
        inc = f'-I"{RT / "runtime" / "spu"}" -I"{RT / "include"}" -I"{ROOT / "src"}"'
        flags = f"/O2 /MD -msse4.1 -DSPU_LS_NO_PROBES -DSPU_CODEGEN_HELPERS -D_CRT_SECURE_NO_WARNINGS {inc}"
        cc = r'"C:\Program Files\LLVM\bin\clang-cl.exe"'
        vcvars = r'call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul'
        objs = []
        cmds = [vcvars]
        for name in sources:
            obj = tmp / f"{name}.obj"
            objs.append(f'"{obj}"')
            cmds.append(f'{cc} /c {flags} "{tmp / name / "spu_recomp.c"}" /Fo:"{obj}"')
        exe = tmp / "diff_bench.exe"
        cmds.append(f'{cc} {flags} "{tmp / "harness.c"}" "{tmp / "ref.c"}" {" ".join(objs)} /Fe:"{exe}"')
        bat = tmp / "build.cmd"
        bat.write_text("@echo off\n" + "\n".join(f"{c} || exit /b 1" for c in cmds) + "\n", encoding="ascii")
        r = subprocess.run(["cmd", "/c", str(bat)], capture_output=True, text=True)
        if r.returncode != 0:
            print(r.stdout)
            print(r.stderr)
            return r.returncode

        for label, env_ov in [
            ("AVX2 ON (default shipping on AVX2 CPU)", {"GT5P_SPU_W6_AVX2": "1", "GT5P_SPU_SELFLOOP": "1"}),
            ("AVX2 OFF (SSE4.1 fallback on non-AVX2 CPU)", {"GT5P_SPU_W6_AVX2": "0", "GT5P_SPU_SELFLOOP": "0"}),
        ]:
            print(f"\n=== {label} ===")
            env = os.environ.copy()
            env.update(env_ov)
            rr = subprocess.run([str(exe)], env=env, text=True)
            if rr.returncode != 0:
                print(f"diff_bench exited with {rr.returncode} (0x{rr.returncode & 0xFFFFFFFF:08X})")
                return rr.returncode
    return 0


if __name__ == "__main__":
    sys.exit(main())
