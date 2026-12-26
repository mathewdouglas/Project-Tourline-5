"""Sensitivity + micro-benchmark check for 4-way tex_csum and rt_guest_hash (RSX_HASH_FAST=1 vs =0)."""
from pathlib import Path
import os, shutil, subprocess, sys, tempfile

C_SRC = r'''
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <windows.h>

typedef uint8_t  u8;
typedef uint32_t u32;
typedef uint64_t u64;

static u32 tex_csum_old(const u8* base, u32 nbytes) {
    u32 h = 2166136261u;
    u32 step = nbytes > 16384u ? nbytes / 1024u : 4u;
    for (u32 i = 0; i + 3 < nbytes; i += step) {
        u32 w32; memcpy(&w32, base + i, sizeof w32);
        h ^= w32; h *= 16777619u;
    }
    return h;
}

static u32 tex_csum_new(const u8* base, u32 nbytes) {
    if (nbytes <= 16384u) {
        u64 h0 = 0xCBF29CE484222325ull, h1 = 0x9E3779B97F4A7C15ull,
            h2 = 0xC2B2AE3D27D4EB4Full, h3 = 0x165667B19E3779F9ull;
        u32 i = 0;
        for (; i + 32u <= nbytes; i += 32u) {
            u64 w[4]; memcpy(w, base + i, sizeof w);
            h0 = (h0 ^ w[0]) * 0x100000001B3ull;
            h1 = (h1 ^ w[1]) * 0x100000001B3ull;
            h2 = (h2 ^ w[2]) * 0x100000001B3ull;
            h3 = (h3 ^ w[3]) * 0x100000001B3ull;
        }
        u64 h = h0 ^ ((h1 << 17) | (h1 >> 47)) ^ ((h2 << 31) | (h2 >> 33)) ^ ((h3 << 47) | (h3 >> 17));
        for (; i + 4u <= nbytes; i += 4u) { u32 w32; memcpy(&w32, base + i, 4); h = (h ^ w32) * 0x100000001B3ull; }
        return (u32)(h ^ (h >> 32));
    }
    const u32 step = nbytes / 1024u;
    const u32 step4 = step * 4u;
    u32 h0 = 2166136261u, h1 = 0x9E3779B1u, h2 = 0x85EBCA77u, h3 = 0xC2B2AE3Du;
    u32 i = 0;
    for (; i + step * 3u + 3u < nbytes; i += step4) {
        u32 w0, w1, w2, w3;
        memcpy(&w0, base + i, 4);
        memcpy(&w1, base + i + step, 4);
        memcpy(&w2, base + i + step * 2u, 4);
        memcpy(&w3, base + i + step * 3u, 4);
        h0 = (h0 ^ w0) * 16777619u;
        h1 = (h1 ^ w1) * 16777619u;
        h2 = (h2 ^ w2) * 16777619u;
        h3 = (h3 ^ w3) * 16777619u;
    }
    u32 h = h0 ^ ((h1 << 7) | (h1 >> 25)) ^ ((h2 << 15) | (h2 >> 17)) ^ ((h3 << 23) | (h3 >> 9));
    for (; i + 3u < nbytes; i += step) {
        u32 w32; memcpy(&w32, base + i, 4);
        h = (h ^ w32) * 16777619u;
    }
    return h;
}

static u64 rt_hash_old(const u8* p, u64 n) {
    u64 h = 1469598103934665603ull, i = 0;
    for (; i + 8 <= n; i += 8) { u64 v; memcpy(&v, p + i, 8); h = (h ^ v) * 1099511628211ull; }
    for (; i < n; i++) h = (h ^ p[i]) * 1099511628211ull;
    return h;
}

static u64 rt_hash_new(const u8* p, u64 n) {
    u64 h0 = 0xCBF29CE484222325ull, h1 = 0x9E3779B97F4A7C15ull,
        h2 = 0xC2B2AE3D27D4EB4Full, h3 = 0x165667B19E3779F9ull;
    u64 i = 0;
    for (; i + 32u <= n; i += 32u) {
        u64 w[4]; memcpy(w, p + i, sizeof w);
        h0 = (h0 ^ w[0]) * 1099511628211ull;
        h1 = (h1 ^ w[1]) * 1099511628211ull;
        h2 = (h2 ^ w[2]) * 1099511628211ull;
        h3 = (h3 ^ w[3]) * 1099511628211ull;
    }
    u64 h = h0 ^ ((h1 << 17) | (h1 >> 47)) ^ ((h2 << 31) | (h2 >> 33)) ^ ((h3 << 47) | (h3 >> 17));
    for (; i + 8u <= n; i += 8u) { u64 v; memcpy(&v, p + i, 8); h = (h ^ v) * 1099511628211ull; }
    for (; i < n; i++) h = (h ^ p[i]) * 1099511628211ull;
    return h;
}

static double now_ms(void) {
    LARGE_INTEGER f, c;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart * 1000.0 / (double)f.QuadPart;
}

int main(void) {
    const u32 N = 1280 * 720 * 4; /* 3.68 MB */
    u8* buf = (u8*)malloc(N);
    u32 rng = 0x13572468u;
    for (u32 i = 0; i < N; i++) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; buf[i] = (u8)rng; }

    /* Sensitivity: flip every byte in a 12 KB cube (dense) and verify change detected. */
    const u32 dsz = 12288u;
    u32 base_d = tex_csum_new(buf, dsz);
    for (u32 i = 0; i < dsz; i++) {
        buf[i] ^= 1u;
        if (tex_csum_new(buf, dsz) == base_d) { fprintf(stderr, "FAIL dense miss @%u\n", i); return 1; }
        buf[i] ^= 1u;
    }
    /* Sensitivity: flip every sampled word in sparse 1 MB texture */
    const u32 ssz = 1048576u, step = ssz / 1024u;
    u32 base_s = tex_csum_new(buf, ssz);
    for (u32 i = 0; i + 3 < ssz; i += step) {
        buf[i] ^= 1u;
        if (tex_csum_new(buf, ssz) == base_s) { fprintf(stderr, "FAIL sparse miss @%u\n", i); return 1; }
        buf[i] ^= 1u;
    }
    /* Sensitivity: flip every byte in a 4111-byte unaligned RT buffer */
    const u32 rsz = 4111u;
    u64 base_r = rt_hash_new(buf, rsz);
    for (u32 i = 0; i < rsz; i++) {
        buf[i] ^= 1u;
        if (rt_hash_new(buf, rsz) == base_r) { fprintf(stderr, "FAIL rt_hash miss @%u\n", i); return 1; }
        buf[i] ^= 1u;
    }

    volatile u64 sink = 0;
    double t0, dt0, dt1;

    t0 = now_ms();
    for (int it = 0; it < 20000; it++) sink ^= tex_csum_old(buf, 12288u);
    dt0 = now_ms() - t0;
    t0 = now_ms();
    for (int it = 0; it < 20000; it++) sink ^= tex_csum_new(buf, 12288u);
    dt1 = now_ms() - t0;
    printf("tex_csum_dense_12KB : %6.2f ms -> %6.2f ms (%.2fx)\n", dt0, dt1, dt0 / dt1);

    t0 = now_ms();
    for (int it = 0; it < 20000; it++) sink ^= tex_csum_old(buf, 1048576u);
    dt0 = now_ms() - t0;
    t0 = now_ms();
    for (int it = 0; it < 20000; it++) sink ^= tex_csum_new(buf, 1048576u);
    dt1 = now_ms() - t0;
    printf("tex_csum_sparse_1MB : %6.2f ms -> %6.2f ms (%.2fx)\n", dt0, dt1, dt0 / dt1);

    t0 = now_ms();
    for (int it = 0; it < 40; it++) sink ^= rt_hash_old(buf, N);
    dt0 = now_ms() - t0;
    t0 = now_ms();
    for (int it = 0; it < 40; it++) sink ^= rt_hash_new(buf, N);
    dt1 = now_ms() - t0;
    printf("rt_guest_hash_720p  : %6.2f ms -> %6.2f ms (%.2fx)\n", dt0, dt1, dt0 / dt1);

    printf("PASS (sink=%llx)\n", (unsigned long long)sink);
    free(buf);
    return 0;
}
'''

root = Path(__file__).resolve().parents[2]
folder = Path(tempfile.mkdtemp(prefix='rsx-hash-', dir=root / 'scratch'))
try:
    c_file = folder / 'test.c'
    c_file.write_text(C_SRC, encoding='utf-8')
    exe = folder / 'test.exe'
    subprocess.run([r'C:\Program Files\LLVM\bin\clang.exe', '-O2', str(c_file), '-o', str(exe)], check=True)
    subprocess.run([str(exe)], check=True, timeout=60)
finally:
    shutil.rmtree(folder, ignore_errors=True)
