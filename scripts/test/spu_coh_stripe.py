#!/usr/bin/env python3
"""Multi-threaded correctness & throughput stress test for striped SPU locklines
(SPU_COH_STRIPE=1 vs SPU_COH_STRIPE=0) using the actual production spu_coherency.c."""
import os
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
RT = Path(os.environ.get("PS3RECOMP_DIR", str(ROOT.parent / "ps3recomp-tourline5")))
CLANG = Path(r"C:\Program Files\LLVM\bin\clang-cl.exe")

TEST_C = r'''
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#define SPU_LS_NO_PROBES
#include "spu_context.h"
#include "spu_coherency.h"

uint8_t* vm_base = NULL;
static uint8_t s_mem[1 << 20];
void spu_ch_wake(spu_context* ctx) { (void)ctx; }
int g_tl_on = 0;
void ps3_tl_rec(int a, uint32_t b, uint32_t c) { (void)a; (void)b; (void)c; }
SPU_THREAD_LOCAL unsigned g_spu_pch_n = 0;
SPU_THREAD_LOCAL uint32_t g_spu_pch[8] = {0};

#define N_THREADS 8
#define ITERS 50000

typedef struct {
    int id;
    uint32_t priv_ea;
    uint32_t shared_ea;
    spu_context ctx;
    uint64_t retries;
} Worker;

static DWORD WINAPI worker_fn(LPVOID arg)
{
    Worker* w = (Worker*)arg;
    spu_context* ctx = &w->ctx;
    memset(ctx, 0, sizeof *ctx);
    ctx->spu_id = (uint32_t)w->id;
    uint8_t local[128];

    for (int i = 0; i < ITERS; i++) {
        /* 1. Private line increment (distinct stripe per thread) */
        uint32_t ea = w->priv_ea;
        for (;;) {
            spu_lockline_lock_ea(ea);
            spu_coh_reserve(ctx, ea);
            memcpy(local, s_mem + ea, 128);
            memcpy(ctx->resv_line, local, 128);
            ctx->resv_ea = ea;
            ctx->resv_valid = 1;
            spu_lockline_unlock_ea(ea);

            uint32_t v;
            memcpy(&v, local, 4);
            v++;
            memcpy(local, &v, 4);

            spu_lockline_lock_ea(ea);
            int ok = 0;
            if (spu_coh_has_resv(ctx, ea) && memcmp(s_mem + ea, ctx->resv_line, 128) == 0) {
                memcpy(s_mem + ea, local, 128);
                spu_coh_clear_resv(ctx, ea);
                ctx->resv_valid = 0;
                spu_coh_notify_write(ea);
                ok = 1;
            } else {
                spu_coh_clear_resv(ctx, ea);
                ctx->resv_valid = 0;
            }
            spu_lockline_unlock_ea(ea);
            if (ok) break;
            w->retries++;
        }

        /* 2. Shared line increment (all 8 threads contend on same line every 8th iter) */
        if ((i & 7) == 0) {
            uint32_t sea = w->shared_ea;
            for (;;) {
                spu_lockline_lock_ea(sea);
                spu_coh_reserve(ctx, sea);
                memcpy(local, s_mem + sea, 128);
                memcpy(ctx->resv_line, local, 128);
                ctx->resv_ea = sea;
                ctx->resv_valid = 1;
                spu_lockline_unlock_ea(sea);

                uint32_t v;
                memcpy(&v, local, 4);
                v++;
                memcpy(local, &v, 4);

                spu_lockline_lock_ea(sea);
                int ok = 0;
                if (spu_coh_has_resv(ctx, sea) && memcmp(s_mem + sea, ctx->resv_line, 128) == 0) {
                    memcpy(s_mem + sea, local, 128);
                    spu_coh_clear_resv(ctx, sea);
                    ctx->resv_valid = 0;
                    spu_coh_notify_write(sea);
                    ok = 1;
                } else {
                    spu_coh_clear_resv(ctx, sea);
                    ctx->resv_valid = 0;
                }
                spu_lockline_unlock_ea(sea);
                if (ok) break;
                w->retries++;
            }
        }
    }
    spu_coh_unregister(ctx);
    return 0;
}

int main(void)
{
    vm_base = s_mem;
    memset(s_mem, 0, sizeof s_mem);
    static Worker ws[N_THREADS];
    HANDLE th[N_THREADS];
    LARGE_INTEGER f, t0, t1;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&t0);

    for (int i = 0; i < N_THREADS; i++) {
        ws[i].id = i;
        ws[i].priv_ea = 0x10000u + (uint32_t)i * 128u;
        ws[i].shared_ea = 0x20000u;
        ws[i].retries = 0;
        th[i] = CreateThread(NULL, 0, worker_fn, &ws[i], 0, NULL);
    }
    /* Concurrent global lockline_lock/unlock from main thread to verify deadlock-freedom */
    for (int k = 0; k < 200; k++) {
        spu_lockline_lock();
        spu_lockline_unlock();
        Sleep(0);
    }
    WaitForMultipleObjects(N_THREADS, th, TRUE, INFINITE);
    QueryPerformanceCounter(&t1);
    for (int i = 0; i < N_THREADS; i++) CloseHandle(th[i]);

    uint64_t tot_retries = 0;
    for (int i = 0; i < N_THREADS; i++) {
        uint32_t v;
        memcpy(&v, s_mem + ws[i].priv_ea, 4);
        if (v != ITERS) {
            fprintf(stderr, "FAIL priv[%d] got %u expected %u\n", i, v, ITERS);
            return 1;
        }
        tot_retries += ws[i].retries;
    }
    uint32_t sv;
    memcpy(&sv, s_mem + 0x20000u, 4);
    uint32_t want_s = (uint32_t)N_THREADS * (ITERS / 8);
    if (sv != want_s) {
        fprintf(stderr, "FAIL shared got %u expected %u\n", sv, want_s);
        return 1;
    }
    double ms = (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)f.QuadPart;
    const char* mode = getenv("SPU_COH_STRIPE");
    printf("PASS spu_coh_stripe (SPU_COH_STRIPE=%s): %.1f ms, retries=%llu\n",
           mode ? mode : "default", ms, (unsigned long long)tot_retries);
    return 0;
}
'''


def main() -> int:
    inc = [f"-I{RT / 'runtime' / 'spu'}", f"-I{RT / 'include'}"]
    with tempfile.TemporaryDirectory() as td:
        td = Path(td)
        (td / "test.c").write_text(TEST_C, encoding="utf-8")
        exe = td / "test.exe"
        subprocess.check_call([
            str(CLANG), "/nologo", "/O2", "-D_CRT_SECURE_NO_WARNINGS", "-msse4.1",
            *inc, str(td / "test.c"), str(RT / "runtime" / "spu" / "spu_coherency.c"),
            f"/Fe{exe}"
        ])
        for val in ("0", "1"):
            env = os.environ.copy()
            env["SPU_COH_STRIPE"] = val
            rc = subprocess.call([str(exe)], env=env)
            if rc != 0:
                return rc
    return 0


if __name__ == "__main__":
    sys.exit(main())
