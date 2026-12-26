"""Offline bit-exact verification & micro-benchmark for 2-vertex AVX2+FMA and SSSE3
kernels in src/gt5p_native_w4_vm.c (GT5P_W4_VM_AVX2_WIDE=1 vs =0)."""
from pathlib import Path
import os, shutil, subprocess, sys, tempfile

C_HARNESS = r'''
#define WIN32_LEAN_AND_MEAN
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include <fcntl.h>
#include <io.h>
#include <windows.h>

/* Pull in the real production implementation directly so we test the exact static kernels. */
#include "gt5p_native_w4_vm.c"

/* Stubs for external lifted/native symbols referenced by gt5p_native_w4_vm.c */
u128 spu_rdch(spu_context* ctx, uint32_t ch) { (void)ctx; (void)ch; u128 z = {0}; return z; }
void spu_wrch(spu_context* ctx, uint32_t ch, u128 val) { (void)ctx; (void)ch; (void)val; }
int gt5p_w4_op_2a_pack(spu_context* ctx, uint32_t w4_ctx) { (void)ctx; (void)w4_ctx; return 0; }
int gt5p_w4_op_21_skin(spu_context* ctx, uint32_t w4_ctx, uint32_t cmd_w0) { (void)ctx; (void)w4_ctx; (void)cmd_w0; return 0; }
int gt5p_w4_op_25_cull(spu_context* ctx, uint32_t w4_ctx) { (void)ctx; (void)w4_ctx; return 0; }
int gt5p_w4_op_2c_dyn(spu_context* ctx, uint32_t w4_ctx) { (void)ctx; (void)w4_ctx; return 0; }
void gt5p_b0196FF40_spu_func_00004650(spu_context* c) { (void)c; }
void gt5p_b0196FF40_spu_func_00005AE0(spu_context* c) { (void)c; }
void gt5p_b0196FF40_spu_func_000069E0(spu_context* c) { (void)c; }
void gt5p_b0196FF40_spu_func_00006ED0(spu_context* c) { (void)c; }
void gt5p_b0196FF40_spu_func_000072A0(spu_context* c) { (void)c; }
void gt5p_b0196FF40_spu_func_000074A0(spu_context* c) { (void)c; }
void gt5p_b0196FF40_spu_func_00007608(spu_context* c) { (void)c; }
void gt5p_b0196FF40_spu_func_00007610(spu_context* c) { (void)c; }
void gt5p_b0196FF40_spu_func_00007B08(spu_context* c) { (void)c; }
void gt5p_b0196FF40_spu_func_00007C98(spu_context* c) { (void)c; }
void gt5p_b0196FF40_spu_func_00008800(spu_context* c) { (void)c; }
void gt5p_b0196FF40_spu_func_00008880(spu_context* c) { (void)c; }
void gt5p_b0196FF40_spu_func_00008C40(spu_context* c) { (void)c; }
void gt5p_b0196FF40_spu_func_00008E80(spu_context* c) { (void)c; }
void spu_set_image(spu_context* c, int32_t i) { c->image_id = (uint32_t)i; }
void spu_indirect_branch(spu_context* c) { (void)c; }
void spu_drain_call_impl(spu_context* c, uint32_t r) { (void)c; (void)r; }
SPU_THREAD_LOCAL void (*g_spu_trampoline_fn)(spu_context*) = NULL;
volatile int g_spu_fast = 1;
int g_spu_drain_ret_fast = 1;
volatile int g_gt5p_keep_small = 0;
volatile long long g_w4_21_fail[12], g_w4_25_fail[8], g_w4_2c_fail[8], g_w4_25_pat[16];
int gt5p_w4_cull_check_on(void) { return 0; }
void gt5p_w4_cull_check(spu_context* c, uint32_t b, uint32_t p, void (*l)(spu_context*, uint32_t, uint32_t)) {
    (void)c; (void)b; (void)p; (void)l;
}

static uint32_t s_rng = 0xDEADBEEFu;
static uint32_t xorshift(void) {
    uint32_t x = s_rng;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    s_rng = x;
    return x;
}

static uint64_t fnv64(const uint8_t* p, size_t n) {
    uint64_t h = 14695981039346656037ull;
    for (size_t i = 0; i < n; i++) { h ^= p[i]; h *= 1099511628211ull; }
    return h;
}

static double now_ms(void) {
    LARGE_INTEGER f, c;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart * 1000.0 / (double)f.QuadPart;
}

int main(int argc, char** argv) {
    const int bench = (argc > 1 && strcmp(argv[1], "--bench") == 0);
    const int check_0a = (argc > 1 && strcmp(argv[1], "--op0a-dump") == 0);
    uint8_t* ls = (uint8_t*)_aligned_malloc(SPU_LS_SIZE, 64);
    uint8_t* dst = (uint8_t*)_aligned_malloc(SPU_LS_SIZE, 64);
    for (uint32_t i = 0; i < SPU_LS_SIZE; i++) ls[i] = (uint8_t)(xorshift() & 0xFFu);

    const float sc[4] = { 0.003921569f, -0.015625f, 1.25f, 0.5f };
    const float bi[4] = { -1.0f, 0.375f, 2.5f, 1.0f };
    const uint32_t off0a[4] = { 0x01000000u, 0x00800000u, 0x02000000u, 0u };

    if (check_0a) {
        _setmode(_fileno(stdout), _O_BINARY);
        /* Dump op_0a output floats so Python can check max ULP between FMA and double. */
        memset(dst, 0, 4096 * 16);
        w4_op_0a_avx2(ls + 0x1000, dst, 512, 11, 11, 10, 0, off0a, sc, bi);
        w4_op_0a_avx2(ls + 0x8000, dst + 512 * 16, 512, 12, 10, 11, 9, off0a, sc, bi);
        fwrite(dst, 1, 1024 * 16, stdout);
        _aligned_free(ls); _aligned_free(dst);
        return 0;
    }

    if (bench) {
        const int ITERS = 4000;
        const uint32_t NV = 1024;
        double t0;

        t0 = now_ms();
        for (int it = 0; it < ITERS; it++) w4_unpack_dec3n_avx2(ls, 0x1000, 16, dst, NV, sc, bi);
        printf("BENCH dec3n %.3f\n", (now_ms() - t0));

        t0 = now_ms();
        for (int it = 0; it < ITERS; it++) w4_unpack_s16_avx2(ls, 0x1000, 16, 3, dst, NV, sc, bi);
        printf("BENCH s16   %.3f\n", (now_ms() - t0));

        t0 = now_ms();
        for (int it = 0; it < ITERS; it++) w4_unpack_u8_avx2(ls, 0x1000, 16, 4, dst, NV, sc, bi);
        printf("BENCH u8    %.3f\n", (now_ms() - t0));

        t0 = now_ms();
        for (int it = 0; it < ITERS; it++) w4_op_0a_avx2(ls + 0x1000, dst, NV, 11, 11, 10, 0, off0a, sc, bi);
        printf("BENCH op0a3 %.3f\n", (now_ms() - t0));

        /* Setup valid float4 + u16 indices for op_23 */
        uint32_t attr_ptrs[1] = { 0x10000u };
        for (uint32_t i = 0; i < 2048 * 4; i++) {
            float f = ((float)(i & 255) - 128.0f) * 0.01f;
            uint32_t u; memcpy(&u, &f, 4); w4_wr32(ls, 0x10000u + i * 4u, u);
        }
        for (uint32_t i = 0; i < NV; i++) {
            uint16_t ix = _byteswap_ushort((uint16_t)(i & 511u));
            memcpy(ls + 0x4000u + i * 2u, &ix, 2);
        }
        t0 = now_ms();
        for (int it = 0; it < ITERS; it++) w4_op_23_avx2(ls, 0x4000u, 1, attr_ptrs, 512, NV, 0.35f);
        printf("BENCH op23  %.3f\n", (now_ms() - t0));

        t0 = now_ms();
        for (int it = 0; it < ITERS; it++) {
            if (w4_vm_wide_on()) w4_pack_tris_64to48_ssse3(dst, ls + 0x1000, 256);
            else {
                for (uint32_t g = 0; g < 256; g++) {
                    const uint8_t* s = ls + 0x1000 + g * 64u;
                    uint8_t* d = dst + g * 48u;
                    memcpy(d+0,s+0,6); memcpy(d+6,s+8,6); memcpy(d+12,s+16,6); memcpy(d+18,s+24,6);
                    memcpy(d+24,s+32,6); memcpy(d+30,s+40,6); memcpy(d+36,s+48,6); memcpy(d+42,s+56,6);
                }
            }
        }
        printf("BENCH op27  %.3f\n", (now_ms() - t0));

        _aligned_free(ls); _aligned_free(dst);
        return 0;
    }

    /* Bit-exact hash checks for dec3n, s16, u8, op23, op27 */
    uint64_t h_dec3n = 0, h_s16 = 0, h_u8 = 0, h_op23 = 0, h_op27 = 0;
    const uint32_t counts[] = { 4, 8, 12, 16, 100, 512, 1024 };
    const uint32_t strides[] = { 4, 8, 12, 16, 28, 48 };
    for (size_t ci = 0; ci < sizeof(counts)/sizeof(counts[0]); ci++) {
        for (size_t si = 0; si < sizeof(strides)/sizeof(strides[0]); si++) {
            uint32_t nv = counts[ci], st = strides[si];
            memset(dst, 0xCC, nv * 16);
            w4_unpack_dec3n_avx2(ls, 0x1004, st, dst, nv, sc, bi);
            h_dec3n ^= fnv64(dst, nv * 16); h_dec3n *= 1099511628211ull;
            for (uint32_t cc = 1; cc <= 4; cc++) {
                memset(dst, 0xCC, nv * 16);
                w4_unpack_s16_avx2(ls, 0x2002, st, cc, dst, nv, sc, bi);
                h_s16 ^= fnv64(dst, nv * 16); h_s16 *= 1099511628211ull;
                memset(dst, 0xCC, nv * 16);
                w4_unpack_u8_avx2(ls, 0x3001, st, cc, dst, nv, sc, bi);
                h_u8 ^= fnv64(dst, nv * 16); h_u8 *= 1099511628211ull;
            }
        }
    }

    /* op23 */
    uint32_t attr_ptrs[2] = { 0x10000u, 0x20000u };
    for (uint32_t a = 0; a < 2; a++) {
        for (uint32_t i = 0; i < 1024 * 4; i++) {
            float f = ((float)((i * 37 + a * 19) & 255) - 128.0f) * 0.03125f;
            uint32_t u; memcpy(&u, &f, 4); w4_wr32(ls, attr_ptrs[a] + i * 4u, u);
        }
    }
    for (uint32_t i = 0; i < 512; i++) {
        uint16_t ix = _byteswap_ushort((uint16_t)((i * 13) & 255u));
        memcpy(ls + 0x4000u + i * 2u, &ix, 2);
    }
    w4_op_23_avx2(ls, 0x4000u, 2, attr_ptrs, 256, 512, 0.375f);
    h_op23 = fnv64(ls + 0x10000u, 1024 * 16) ^ fnv64(ls + 0x20000u, 1024 * 16);

    /* op27 */
    memset(dst, 0xCC, 257 * 48);
    if (w4_vm_wide_on()) w4_pack_tris_64to48_ssse3(dst, ls + 0x5000, 257);
    else {
        for (uint32_t g = 0; g < 257; g++) {
            const uint8_t* s = ls + 0x5000 + g * 64u;
            uint8_t* d = dst + g * 48u;
            memcpy(d+0,s+0,6); memcpy(d+6,s+8,6); memcpy(d+12,s+16,6); memcpy(d+18,s+24,6);
            memcpy(d+24,s+32,6); memcpy(d+30,s+40,6); memcpy(d+36,s+48,6); memcpy(d+42,s+56,6);
        }
    }
    h_op27 = fnv64(dst, 257 * 48);

    printf("HASH dec3n=%016llx s16=%016llx u8=%016llx op23=%016llx op27=%016llx\n",
           (unsigned long long)h_dec3n, (unsigned long long)h_s16,
           (unsigned long long)h_u8, (unsigned long long)h_op23, (unsigned long long)h_op27);
    _aligned_free(ls); _aligned_free(dst);
    return 0;
}
'''

root = Path(__file__).resolve().parents[2]
runtime = Path(os.environ.get('PS3RECOMP_DIR', root.parent / 'ps3recomp-tourline5')).resolve()
folder = Path(tempfile.mkdtemp(prefix='w4-wide-', dir=root / 'scratch'))
try:
    c_file = folder / 'test.c'
    c_file.write_text(C_HARNESS, encoding='utf-8')
    exe = folder / 'test.exe'
    subprocess.run([
        r'C:\Program Files\LLVM\bin\clang.exe', '-O2', '-mavx2', '-mfma', '-Wno-deprecated-declarations',
        '-I', str(root / 'src'),
        '-I', str(runtime / 'runtime/spu'),
        '-I', str(runtime / 'include'),
        str(c_file), '-o', str(exe),
    ], check=True)

    for fma in ('0', '1'):
        env0 = dict(os.environ, GT5P_W4_VM_FMA=fma, GT5P_W4_VM_AVX2_WIDE='0')
        env1 = dict(os.environ, GT5P_W4_VM_FMA=fma, GT5P_W4_VM_AVX2_WIDE='1')
        out0 = subprocess.check_output([str(exe)], env=env0, text=True, timeout=60).strip()
        out1 = subprocess.check_output([str(exe)], env=env1, text=True, timeout=60).strip()
        print(f'FMA={fma} narrow:', out0)
        print(f'FMA={fma} wide:  ', out1)
        if out0 != out1:
            print(f'FAIL: mismatch with FMA={fma}!', file=sys.stderr)
            sys.exit(1)

    # Check op_0a FMA=1 wide vs double reference: max 1 ULP (same contract as hardware FMA in dec3n/s16/u8/op23)
    import struct
    raw_ref = subprocess.check_output([str(exe), '--op0a-dump'],
                                      env=dict(os.environ, GT5P_W4_VM_FMA='0', GT5P_W4_VM_AVX2_WIDE='0'),
                                      timeout=60)
    raw_fma = subprocess.check_output([str(exe), '--op0a-dump'],
                                      env=dict(os.environ, GT5P_W4_VM_FMA='1', GT5P_W4_VM_AVX2_WIDE='1'),
                                      timeout=60)
    max_ulp = 0
    for i in range(0, len(raw_ref), 4):
        u0, = struct.unpack('>I', raw_ref[i:i+4])
        u1, = struct.unpack('>I', raw_fma[i:i+4])
        ulp = abs(u0 - u1)
        if ulp > max_ulp:
            max_ulp = ulp
    print(f'op_0a FMA=1 wide vs double-ref: {len(raw_ref)//4} floats checked, max_ulp={max_ulp}')
    if max_ulp > 1:
        print(f'FAIL: op_0a max_ulp={max_ulp} > 1!', file=sys.stderr)
        sys.exit(1)

    # Benchmark with FMA=1 (default)
    b0 = subprocess.check_output([str(exe), '--bench'],
                                 env=dict(os.environ, GT5P_W4_VM_FMA='1', GT5P_W4_VM_AVX2_WIDE='0'),
                                 text=True, timeout=60).strip().splitlines()
    b1 = subprocess.check_output([str(exe), '--bench'],
                                 env=dict(os.environ, GT5P_W4_VM_FMA='1', GT5P_W4_VM_AVX2_WIDE='1'),
                                 text=True, timeout=60).strip().splitlines()
    for l0, l1 in zip(b0, b1):
        _, name, ms0 = l0.split()
        _, _, ms1 = l1.split()
        f0, f1 = float(ms0), float(ms1)
        spd = f0 / f1 if f1 > 0 else 0.0
        print(f'  {name:8s}: {f0:6.2f} ms -> {f1:6.2f} ms ({spd:5.2f}x)')
    print('PASS: all W4 VM wide AVX2+FMA/SSSE3 kernels verified.')
finally:
    shutil.rmtree(folder, ignore_errors=True)
