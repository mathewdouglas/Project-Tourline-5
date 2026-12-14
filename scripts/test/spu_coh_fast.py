"""Offline unit test + microbenchmark for SPU coherence span scan and SSE2 notify."""
import os
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
rt = Path(os.environ.get("PS3RECOMP_DIR", root.parent / "ps3recomp-tourline5")).resolve()

TEST_C = r"""
#include <assert.h>
#include <intrin.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "spu_coherency.h"

static int s_wakes[32];
void spu_ch_wake(spu_context* ctx) {
    if (ctx) s_wakes[ctx->spu_id & 31u]++;
}
uint8_t* vm_base = NULL;
SPU_THREAD_LOCAL unsigned g_spu_pch_n = 0;
SPU_THREAD_LOCAL uint32_t g_spu_pch[8];
int g_tl_on = 0;
void ps3_tl_rec(int a, uint32_t b, uint32_t c, uint32_t d) { (void)a; (void)b; (void)c; (void)d; }

static int ref_span(uint32_t a0, uint32_t a1) {
    for (uint32_t a = a0; ; a += 128u) {
        if (spu_coh_is_reserved(a)) return 1;
        if (a == a1) break;
    }
    return 0;
}

static uint32_t rng_state = 0x12345678u;
static uint32_t xorshift32(void) {
    uint32_t x = rng_state;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    return rng_state = x;
}

int main(void) {
    /* 1. Unarmed fast path */
    assert(spu_coh_span_reserved(0x40000000u, 0x40003F80u) == 0);
    assert(spu_coh_is_reserved_fast(0x40000000u) == 0);

    /* 2. Reserve sparse lines across 4 GB space, including boundary 0xFFFFFF80 */
    static spu_context ctxs[32];
    memset(ctxs, 0, sizeof(ctxs));
    for (int i = 0; i < 32; i++) ctxs[i].spu_id = (uint32_t)i;

    const uint32_t marks[] = {
        0x00010000u, 0x00010080u, 0x00010380u, 0x00010400u,
        0x40000000u, 0x40000F80u, 0x40003F80u, 0x41002380u,
        0x41007F80u, 0x7FFFFF80u, 0xFFFFFF80u
    };
    for (size_t i = 0; i < sizeof(marks)/sizeof(marks[0]); i++) {
        spu_coh_reserve(&ctxs[i & 31], marks[i]);
        assert(spu_coh_is_reserved_fast(marks[i]) == 1);
        assert(spu_coh_span_reserved(marks[i], marks[i]) == 1);
    }

    /* 3. Exhaustive edge spans around marked lines */
    const uint32_t sizes[] = { 128u, 256u, 512u, 1024u, 2048u, 4096u, 8192u, 16384u };
    for (size_t mi = 0; mi < sizeof(marks)/sizeof(marks[0]); mi++) {
        for (size_t si = 0; si < sizeof(sizes)/sizeof(sizes[0]); si++) {
            uint32_t sz = sizes[si];
            uint32_t m = marks[mi];
            for (int delta = -2; delta <= 2; delta++) {
                uint32_t a0 = m + (uint32_t)(delta * 128);
                uint32_t a1 = a0 + sz - 128u;
                if (a1 < a0) continue;
                int got = spu_coh_span_reserved(a0, a1);
                int exp = ref_span(a0, a1);
                assert(got == exp);
            }
        }
    }

    /* 4. 100,000 random spans */
    for (int t = 0; t < 100000; t++) {
        uint32_t base = (xorshift32() & 0x0003FF80u) | ((t & 1) ? 0x41000000u : 0x40000000u);
        uint32_t sz = sizes[xorshift32() & 7u];
        uint32_t a0 = base & ~127u;
        uint32_t a1 = (a0 + sz - 128u) & ~127u;
        if (a1 < a0) continue;
        assert(spu_coh_span_reserved(a0, a1) == ref_span(a0, a1));
    }

    /* 5. SSE2 notify_write & notify_write_except across all 32 slots */
    for (int i = 0; i < 32; i++) {
        ctxs[i].resv_valid = 1;
        ctxs[i].resv_ea = 0x42000000u + (uint32_t)((i / 4) * 128u);
        ctxs[i].event_status = 0;
        spu_coh_reserve(&ctxs[i], ctxs[i].resv_ea);
    }
    memset(s_wakes, 0, sizeof(s_wakes));
    /* Notify group 3 (slots 12..15) excluding slot 13 */
    spu_coh_notify_write_except(0x42000000u + 3u * 128u + 40u, &ctxs[13]);
    for (int i = 0; i < 32; i++) {
        int expect = (i >= 12 && i <= 15 && i != 13) ? 1 : 0;
        assert(s_wakes[i] == expect);
        assert(ctxs[i].resv_valid == (expect ? 0 : 1));
        assert((ctxs[i].event_status & SPU_EVENT_LR) == (expect ? SPU_EVENT_LR : 0u));
    }
    /* Notify slot 13 via notify_write (no exclusion) */
    spu_coh_notify_write(0x42000000u + 3u * 128u);
    assert(s_wakes[13] == 1 && ctxs[13].resv_valid == 0);
    /* Notify unreserved line -> 0 wakes */
    spu_coh_notify_write(0x43000000u);
    for (int i = 0; i < 32; i++) {
        int expect = (i >= 12 && i <= 15) ? 1 : 0;
        assert(s_wakes[i] == expect);
    }

    /* 6. Microbenchmark: 100,000 x 16 KB unreserved PUT span checks */
    volatile int sink = 0;
    uint64_t t0 = __rdtsc();
    for (int i = 0; i < 100000; i++)
        sink += ref_span(0x44000000u, 0x44003F80u);
    uint64_t dt_old = __rdtsc() - t0;

    t0 = __rdtsc();
    for (int i = 0; i < 100000; i++)
        sink += spu_coh_span_reserved(0x44000000u, 0x44003F80u);
    uint64_t dt_new = __rdtsc() - t0;

    printf("spu_coh_fast PASS (sink=%d): 16KB span old=%.1f cyc, new=%.1f cyc (%.1fx faster)\n",
           sink, (double)dt_old / 100000.0, (double)dt_new / 100000.0,
           dt_new ? (double)dt_old / (double)dt_new : 0.0);
    return 0;
}
"""

(root / "scratch").mkdir(exist_ok=True)
with tempfile.TemporaryDirectory(dir=root / "scratch") as td:
    out = Path(td)
    src = out / "test_coh.c"
    src.write_text(TEST_C, encoding="utf8")
    batch = out / "build.cmd"
    batch.write_text(
        "@echo off\n"
        'set "PATH=C:\\Program Files (x86)\\Microsoft Visual Studio\\Installer;%PATH%"\n'
        'call "C:\\Program Files\\Microsoft Visual Studio\\2022\\Community\\VC\\Auxiliary\\Build\\vcvars64.bat" >nul || exit /b 1\n'
        '"C:\\Program Files\\LLVM\\bin\\clang-cl.exe" /nologo /O2 /MD /std:c17 /D_CRT_SECURE_NO_WARNINGS '
        f'/I"{rt}/include" /I"{rt}/runtime/spu" "{src}" "{rt}/runtime/spu/spu_coherency.c" /Fe:"{out}/test_coh.exe"\n'
        'if errorlevel 1 exit /b 1\n'
        '"C:\\Program Files\\LLVM\\bin\\clang-cl.exe" /nologo /O2 /MD /std:c17 /D_CRT_SECURE_NO_WARNINGS /c '
        f'/I"{rt}/include" /I"{rt}/runtime/spu" /I"{rt}/runtime/memory" /I"{rt}/runtime/syscalls" /I"{rt}/runtime/platform" '
        f'"{rt}/runtime/spu/spu_channels.c" /Fo:"{out}/spu_channels.obj"\n',
        encoding="ascii",
    )
    subprocess.run(["cmd", "/c", str(batch)], cwd=out, check=True)
    for mir in ("1", "0"):
        env = dict(os.environ, SPU_COH_MIRROR=mir)
        subprocess.run([str(out / "test_coh.exe")], env=env, check=True, timeout=20)
