#!/usr/bin/env python3
"""Offline test & benchmark for Wave 7B:
1. sys_lwmutex single-lookup fast path + lazy Win32 semaphore + PS3_LWM_FAST=0 rollback.
2. rsx_process_method switch dispatch + RSX_CMD_FAST=0 parity & microbenchmark.
3. nv309e_swz 1-cycle Morton carry bit-exactness across square & non-square mip dimensions.
"""
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
RT = Path(os.environ.get("PS3RECOMP_DIR", ROOT / "scratch" / "runtime"))

HARNESS_C = r'''
#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>

/* ---- 1. Test nv309e_swz 1-cycle Morton carry bit-exactness ---- */
static uint32_t ref_nv309e_swz(uint32_t x, uint32_t y, uint32_t l2w, uint32_t l2h)
{
    uint32_t n = l2w < l2h ? l2w : l2h, off = 0;
    for (uint32_t i = 0; i < n; i++)
        off |= (((x >> i) & 1u) << (2 * i)) | (((y >> i) & 1u) << (2 * i + 1));
    if (l2w > l2h)      off |= (x >> n) << (2 * n);
    else if (l2h > l2w) off |= (y >> n) << (2 * n);
    return off;
}

static void test_nv309e_swz(void)
{
    uint64_t checked = 0;
    for (uint32_t l2w = 0; l2w <= 9; l2w++) {
        for (uint32_t l2h = 0; l2h <= 9; l2h++) {
            if (l2w + l2h > 14) continue; /* up to 16384 pixels per shape */
            const uint32_t w = 1u << l2w, h = 1u << l2h;
            const uint32_t n = l2w < l2h ? l2w : l2h;
            const uint32_t inter = n ? ((1u << (2u * n)) - 1u) : 0u;
            const uint32_t xmask = (0x55555555u & inter) | (l2w > l2h ? (((1u << (l2w - n)) - 1u) << (2u * n)) : 0u);
            const uint32_t ymask = (0xAAAAAAAAu & inter) | (l2h > l2w ? (((1u << (l2h - n)) - 1u) << (2u * n)) : 0u);
            uint32_t sy = 0;
            for (uint32_t y = 0; y < h; y++) {
                uint32_t sx = 0;
                for (uint32_t x = 0; x < w; x++) {
                    uint32_t got = sx | sy;
                    uint32_t ref = ref_nv309e_swz(x, y, l2w, l2h);
                    if (got != ref) {
                        fprintf(stderr, "FAIL nv309e_swz l2w=%u l2h=%u (%u,%u): got=%u ref=%u\n",
                                l2w, l2h, x, y, got, ref);
                        exit(1);
                    }
                    sx = (sx - xmask) & xmask;
                    checked++;
                }
                sy = (sy - ymask) & ymask;
            }
        }
    }
    printf("PASS nv309e_swz Morton carry: %llu coordinates bit-exact\n", (unsigned long long)checked);
}

/* ---- 2. Test production rsx_commands.c switch dispatch ---- */
#include "rsx_commands.c"

uint8_t* vm_base = NULL;
volatile int g_ps3_ab = -1;
uint32_t ppu_hle_inject_base = 0x20000000u;
void vm_write32(uint32_t a, uint32_t v) { (void)a; (void)v; }
uint32_t vm_read32(uint32_t a) { (void)a; return 0; }
void rsx_d3d12_zpass_method(u32 m, u32 d) { (void)m; (void)d; }
void cellGcmProcessReportMethod(u32 m, u32 d) { (void)m; (void)d; }
uint32_t cellGcm_trace_getoff(void) { return 0; }
long long pad_milestone_age_ms(const char* s) { (void)s; return 0; }
void ps3_tl_rec(char tag, uint32_t a, uint32_t b) { (void)tag; (void)a; (void)b; }
volatile int g_tl_on = 0;
#undef ps3_ms
void ps3_ms(const char* name) { (void)name; }
uint32_t g_ps3_frec_cnt[PS3_FRC_N];
ps3_geotrace_fn volatile g_ps3_geotrace = NULL;
ps3_frec_fn volatile g_ps3_frec = NULL;

static int s_draws = 0, s_clears = 0;
static void mock_clear(void* u, u32 m, u32 c, float d, u8 s) { (void)u; (void)m; (void)c; (void)d; (void)s; s_clears++; }
static void mock_draw_arr(void* u, u32 p, u32 f, u32 c) { (void)u; (void)p; (void)f; (void)c; s_draws++; }
static void mock_draw_idx(void* u, u32 p, u32 f, u32 c) { (void)u; (void)p; (void)f; (void)c; s_draws++; }

static void test_rsx_commands(void)
{
    static rsx_backend be;
    memset(&be, 0, sizeof be);
    be.clear = mock_clear;
    be.draw_arrays = mock_draw_arr;
    be.draw_indexed = mock_draw_idx;
    rsx_set_backend(&be);

    static rsx_state st;
    rsx_state_init(&st);
    const struct { u32 m, d; } ops[] = {
        { NV4097_SET_VIEWPORT_HORIZONTAL, (1280u << 16) | 10u },
        { NV4097_SET_VIEWPORT_VERTICAL,   (720u  << 16) | 20u },
        { NV4097_SET_SCISSOR_HORIZONTAL,  (640u  << 16) | 4u  },
        { NV4097_SET_SCISSOR_VERTICAL,    (360u  << 16) | 8u  },
        { NV4097_SET_COLOR_MASK,          0x01010100u },
        { NV4097_SET_ALPHA_TEST_ENABLE,   1u },
        { NV4097_SET_ALPHA_FUNC,          0x0204u },
        { NV4097_SET_ALPHA_REF,           0x80u },
        { NV4097_SET_BLEND_ENABLE,        1u },
        { NV4097_SET_BLEND_FUNC_SFACTOR,  0x0302u },
        { NV4097_SET_BLEND_FUNC_DFACTOR,  0x0303u },
        { NV4097_SET_BLEND_EQUATION,      0x8006u },
        { NV4097_SET_BLEND_COLOR,         0x11223344u },
        { NV4097_SET_DEPTH_TEST_ENABLE,   1u },
        { NV4097_SET_DEPTH_FUNC,          0x0203u },
        { NV4097_SET_DEPTH_MASK,          0u },
        { 0x0A68u,                        1u },
        { 0x0A78u,                        0x3F800000u },
        { 0x0A7Cu,                        0x40000000u },
        { NV4097_SET_STENCIL_TEST_ENABLE, 1u },
        { NV4097_SET_STENCIL_FUNC,        0x0202u },
        { NV4097_SET_STENCIL_FUNC_REF,    0x55u },
        { NV4097_SET_STENCIL_FUNC_MASK,   0xAAu },
        { NV4097_SET_CULL_FACE_ENABLE,    1u },
        { NV4097_SET_CULL_FACE,           0x0405u },
        { NV4097_SET_FRONT_FACE,          0x0901u },
        { NV4097_SET_SHADER_PROGRAM,      0x00123451u },
        { NV4097_SET_SHADER_CONTROL,      0x00000400u },
        { NV4097_SET_SHADER_WINDOW,       0x00001000u },
        { NV4097_SET_INDEX_ARRAY_ADDRESS, 0x00200000u },
        { NV4097_SET_INDEX_ARRAY_DMA,     0x00000001u },
        { NV4097_SET_COLOR_CLEAR_VALUE,   0xFF102030u },
        { NV4097_CLEAR_SURFACE,           0xF3u },
        { NV4097_SET_BEGIN_END,           RSX_PRIMITIVE_TRIANGLES },
        { NV4097_DRAW_ARRAYS,             (35u << 24) | 0u },
        { NV4097_DRAW_INDEX_ARRAY,        (11u << 24) | 6u },
        { NV4097_SET_BEGIN_END,           0u },
        { 0x0050u,                        0xCAFEBABEu },
        { 0x1D7Cu,                        0x12u },
        { 0x1FECu,                        0x34u },
        { 0x1DACu,                        1u },
        { 0x1DB0u,                        0xFFFFu },
        { 0x1738u,                        0x100u },
        { 0x173Cu,                        0x20u },
        { 0xE920u,                        0u },
    };
    const size_t nops = sizeof(ops) / sizeof(ops[0]);
    for (size_t i = 0; i < nops; i++) {
        int rc = rsx_process_method(&st, ops[i].m, ops[i].d);
        assert(rc == 0);
    }
    assert(st.viewport_x == 10 && st.viewport_w == 1280);
    assert(st.viewport_y == 20 && st.viewport_h == 720);
    assert(st.scissor_x == 4 && st.scissor_w == 640);
    assert(st.scissor_y == 8 && st.scissor_h == 360);
    assert(st.color_mask == 0x01010100u);
    assert(st.blend_color == 0x11223344u);
    assert(st.poly_offset_fill == 1 && st.poly_offset_factor == 1.0f && st.poly_offset_bias == 2.0f);
    assert(st.shader_program == 0x00123451u && st.fragment_program_addr == 0x00123450u);
    assert(st.index_array_offset == 0x00200000u && st.index_array_dma == 1u);
    assert(g_rsx_last_reference == 0xCAFEBABEu);
    assert(st.restart_index_enable == 1 && st.restart_index == 0xFFFFu);
    assert(st.vertex_base_offset == 0x100u && st.vertex_base_index == 0x20u);
    assert(s_clears == 1 && s_draws == 2);

    /* Microbenchmark: 100k passes of non-hot state methods */
    LARGE_INTEGER fq, t0, t1;
    QueryPerformanceFrequency(&fq);
    QueryPerformanceCounter(&t0);
    for (int it = 0; it < 100000; it++) {
        for (size_t i = 0; i < nops; i++)
            rsx_process_method(&st, ops[i].m, ops[i].d);
    }
    QueryPerformanceCounter(&t1);
    double ms = 1000.0 * (double)(t1.QuadPart - t0.QuadPart) / (double)fq.QuadPart;
    double ns_per = (ms * 1e6) / (100000.0 * (double)nops);
    const char* mode = getenv("RSX_CMD_FAST");
    printf("PASS rsx_commands (RSX_CMD_FAST=%s): %.2f ms (%.2f ns/method, draws=%d)\n",
           mode ? mode : "default", ms, ns_per, s_draws);
}

int main(void)
{
    test_nv309e_swz();
    test_rsx_commands();
    return 0;
}
'''

LWM_HARNESS_CPP = r'''
#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>

#include "ppu_recomp.h"

static uint8_t s_guest_mem[0x200000];
extern "C" {
uint8_t* vm_base = s_guest_mem;
volatile long long g_gcm_ref_pub_count = 0;
void ps3_hle_register_ctx(uint32_t nid, const char* name, void (*fn)(ppu_context*)) { (void)nid; (void)name; (void)fn; }
uint32_t vm_read32(uint64_t a) { uint32_t v; memcpy(&v, vm_base + (uint32_t)a, 4); return _byteswap_ulong(v); }
uint64_t vm_read64(uint64_t a) { uint64_t v; memcpy(&v, vm_base + (uint32_t)a, 8); return _byteswap_uint64(v); }
uint8_t  vm_read8(uint64_t a)  { return vm_base[(uint32_t)a]; }
void vm_write32(uint64_t a, uint32_t v) { v = _byteswap_ulong(v); memcpy(vm_base + (uint32_t)a, &v, 4); }
void vm_write64(uint64_t a, uint64_t v) { v = _byteswap_uint64(v); memcpy(vm_base + (uint32_t)a, &v, 8); }
void vm_write8(uint64_t a, uint8_t v)   { vm_base[(uint32_t)a] = v; }
void ps3_gcm_pump_if_present(void) {}
void ppu_tls_set_template(uint32_t a, uint32_t b, uint32_t c) { (void)a; (void)b; (void)c; }
unsigned long long ppu_thread_cpu_us(unsigned tid) { (void)tid; return 0; }
unsigned ppu_thread_prof_pc(unsigned tid) { (void)tid; return 0; }
int ps3_user_mem_accounting(void) { return 0; }
void ps3_user_mem_charge(long long d) { (void)d; }
int64_t sys_ppu_thread_create(ppu_context* ctx) { (void)ctx; return 0; }
int64_t sys_ppu_thread_exit(ppu_context* ctx) { (void)ctx; return 0; }
unsigned int cellGcmSetupContext(unsigned int a, unsigned int b, unsigned int c, unsigned int d,
    unsigned int (*e)(unsigned int, unsigned int), void (*f)(unsigned int, unsigned int)) {
    (void)a;(void)b;(void)c;(void)d;(void)e;(void)f; return 0;
}
void cellGcm_fifo_recycle(unsigned int a) { (void)a; }
void ppu_register_function(uint64_t a, void (*f)(ppu_context*)) { (void)a; (void)f; }
void ps3_net_host_register(unsigned int (*f)(unsigned int, unsigned int)) { (void)f; }
void np_score_register_ctx(void) {}
void spu_raw_note_image(uint32_t a, uint32_t b) { (void)a; (void)b; }
void ps3_clock_log(const char* w) { (void)w; }
uint32_t ppu_hle_inject_base = 0x20000000u;
}

#include "ppu_sysprx.cpp"

static volatile long s_shared = 0;
struct WorkerArg { uint32_t lwm; uint64_t tid; int iters; };
static DWORD WINAPI worker_fn(LPVOID p)
{
    WorkerArg* a = (WorkerArg*)p;
    ppu_context ctx;
    memset(&ctx, 0, sizeof ctx);
    ctx.thread_id = a->tid;
    for (int i = 0; i < a->iters; i++) {
        ctx.gpr[3] = a->lwm; ctx.gpr[4] = 0;
        sys_lwmutex_lock(&ctx);
        assert(ctx.gpr[3] == 0);
        long v = s_shared;
        s_shared = v + 1;
        ctx.gpr[3] = a->lwm;
        sys_lwmutex_unlock(&ctx);
    }
    return 0;
}

int main(void)
{
    ppu_context ctx;
    memset(&ctx, 0, sizeof ctx);
    ctx.thread_id = 2;

    /* 1. Verify slot size slimming (<= 48 bytes) */
    assert(sizeof(struct LwmSlot) <= 48);

    /* 2. Create, lock, recursive lock, trylock, unlock, destroy */
    const uint32_t lwm = 0x10000u;
    ctx.gpr[3] = lwm; ctx.gpr[4] = 0;
    sys_lwmutex_create(&ctx);
    assert(ctx.gpr[3] == 0);
    struct LwmSlot* sl = lwm_find(lwm);
    assert(sl != nullptr);
    if (lwm_fast_on() && lwm_futex_on()) {
        assert(sl->sem == nullptr); /* lazy Win32 kernel semaphore not created */
    }

    ctx.gpr[3] = lwm; ctx.gpr[4] = 0;
    sys_lwmutex_lock(&ctx); assert(ctx.gpr[3] == 0);
    /* recursive lock */
    ctx.gpr[3] = lwm; ctx.gpr[4] = 0;
    sys_lwmutex_lock(&ctx); assert(ctx.gpr[3] == 0);
    assert(lwm_recur_sl(sl, lwm) == 2);

    /* another thread trylock -> EBUSY, timed lock -> ETIMEDOUT */
    ppu_context ctx2; memset(&ctx2, 0, sizeof ctx2); ctx2.thread_id = 3;
    ctx2.gpr[3] = lwm;
    sys_lwmutex_trylock(&ctx2);
    assert((uint32_t)ctx2.gpr[3] == 0x8001000Bu);
    ctx2.gpr[3] = lwm; ctx2.gpr[4] = 5000; /* 5 ms timeout */
    sys_lwmutex_lock(&ctx2);
    assert((uint32_t)ctx2.gpr[3] == 0x8001000Bu);

    /* unwind recursive locks */
    ctx.gpr[3] = lwm; sys_lwmutex_unlock(&ctx); assert(lwm_recur_sl(sl, lwm) == 1);
    ctx.gpr[3] = lwm; sys_lwmutex_unlock(&ctx); assert(lwm_recur_sl(sl, lwm) == 0);

    /* 3. Two-thread contention correctness */
    s_shared = 0;
    WorkerArg a1 = { lwm, 10, 50000 }, a2 = { lwm, 11, 50000 };
    HANDLE h1 = CreateThread(NULL, 0, worker_fn, &a1, 0, NULL);
    HANDLE h2 = CreateThread(NULL, 0, worker_fn, &a2, 0, NULL);
    WaitForSingleObject(h1, INFINITE); WaitForSingleObject(h2, INFINITE);
    CloseHandle(h1); CloseHandle(h2);
    assert(s_shared == 100000);

    /* 4. Uncontended throughput microbenchmark (2M lock/unlock pairs) */
    LARGE_INTEGER fq, t0, t1;
    QueryPerformanceFrequency(&fq);
    QueryPerformanceCounter(&t0);
    for (int i = 0; i < 2000000; i++) {
        ctx.gpr[3] = lwm; ctx.gpr[4] = 0;
        sys_lwmutex_lock(&ctx);
        ctx.gpr[3] = lwm;
        sys_lwmutex_unlock(&ctx);
    }
    QueryPerformanceCounter(&t1);
    double ms = 1000.0 * (double)(t1.QuadPart - t0.QuadPart) / (double)fq.QuadPart;

    /* 5. Verify ps3_system_time_us monotonic and close to QPC */
    uint64_t u0 = ps3_system_time_us();
    Sleep(15);
    uint64_t u1 = ps3_system_time_us();
    assert(u1 > u0 && (u1 - u0) >= 10000 && (u1 - u0) < 200000);

    /* 6. Destroy & slot reclaim */
    ctx.gpr[3] = lwm;
    sys_lwmutex_destroy_counted(&ctx);
    if (lwm_futex_on()) assert(lwm_find(lwm) == nullptr);

    const char* mode = getenv("PS3_LWM_FAST");
    printf("PASS sys_lwmutex (PS3_LWM_FAST=%s, sizeof(LwmSlot)=%zu): 2M pairs in %.2f ms (%.1f ns/pair)\n",
           mode ? mode : "default", sizeof(struct LwmSlot), ms, (ms * 1e6) / 2000000.0);
    return 0;
}
'''


def find_vcvars():
    vswhere = Path(os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)")) / \
        "Microsoft Visual Studio" / "Installer" / "vswhere.exe"
    inst = subprocess.check_output(
        [str(vswhere), "-latest", "-property", "installationPath"], text=True
    ).strip()
    return Path(inst) / "VC" / "Auxiliary" / "Build" / "vcvars64.bat"


def main():
    vcvars = find_vcvars()
    clang_cl = r"C:\Program Files\LLVM\bin\clang-cl.exe"
    tmp = Path(tempfile.mkdtemp(prefix="lwm-rsx-fast-"))
    try:
        (tmp / "ppu_recomp.h").write_text(
            '#pragma once\n#include <stdint.h>\n#include "ppu_context.h"\n',
            encoding="ascii",
        )
        c_src = tmp / "rsx_test.c"
        cpp_src = tmp / "lwm_test.cpp"
        c_exe = tmp / "rsx_test.exe"
        cpp_exe = tmp / "lwm_test.exe"
        c_src.write_text(HARNESS_C, encoding="utf-8")
        cpp_src.write_text(LWM_HARNESS_CPP, encoding="utf-8")

        incs = " ".join(f'/I"{p}"' for p in [
            tmp, RT / "include", RT / "runtime", RT / "runtime" / "ppu",
            RT / "runtime" / "memory", RT / "runtime" / "syscalls", RT / "libs" / "video",
        ])
        bat = tmp / "build.cmd"
        bat.write_text(
            f'@echo off\r\n'
            f'call "{vcvars}" >nul || exit /b 1\r\n'
            f'"{clang_cl}" /nologo /O2 /TC {incs} "{c_src}" /Fe:"{c_exe}" || exit /b 1\r\n'
            f'"{clang_cl}" /nologo /O2 /TP /EHsc {incs} "{cpp_src}" /Fe:"{cpp_exe}" || exit /b 1\r\n',
            encoding="ascii",
        )
        subprocess.run(["cmd", "/c", str(bat)], check=True)

        for val in ("0", "1"):
            env = dict(os.environ, RSX_CMD_FAST=val)
            subprocess.run([str(c_exe)], env=env, check=True)
        for val in ("0", "1"):
            env = dict(os.environ, PS3_LWM_FAST=val)
            subprocess.run([str(cpp_exe)], env=env, check=True)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print("lwm_rsx_fast: ALL PASS")


if __name__ == "__main__":
    main()
