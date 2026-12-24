"""A finished command block becomes visible to the RSX walker whole (spu_put_head_last).

GT5's SPU jobs release a block with one PUT that starts with the word the walker waits at. Copied in
order, the walker can follow the new head into last frame's words: four freezes stopped at such a word
(#85; Monza, 2026-12-23 to 25).

Runs the runtime's own function: a writer publishes blocks of 32 to 4096 bytes over 0xFFFFFFFF or a
park JUMP, a reader waits for the head and then reads the block. No word may be an old one. In order
(SPU_PUT_HEAD_LAST=0) the same reader must see some, or the test would prove nothing. Also: the bytes
are those of a plain copy, nothing outside is touched, and any other target word keeps the plain copy.
"""
import os
import pathlib
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/test'))
import native_w6

runtime = pathlib.Path(os.environ.get('PS3RECOMP_DIR') or ROOT / 'scratch/runtime')
s = (runtime / 'runtime/spu/spu_dma.h').read_text(encoding='utf-8')
i = s.index('static inline int spu_put_head_last(')
code = s[i:s.index('\n}\n', i) + 3]
c = (runtime / 'runtime/spu/spu_channels.c').read_text(encoding='utf-8')
assert s.count('if (!spu_put_head_last(') == 2 and c.count('if (!spu_put_head_last(') == 4   # every PUT copy
SRC = r'''
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
''' + code + r'''
static __declspec(align(128)) uint8_t ring[4096 + 256];
static uint8_t src[4096];
static volatile LONG turn, stop;          /* turn: odd = the reader's */
static volatile uint32_t bytes, gen;
static long long blocks, torn;
static uint32_t be(uint32_t v) { return __builtin_bswap32(v); }
static DWORD WINAPI reader(void* p)
{
    (void)p;
    while (!stop) {
        if (!(turn & 1)) { _mm_pause(); continue; }
        volatile uint32_t* w = (volatile uint32_t*)(ring + 128);
        const uint32_t g = gen, n = bytes / 4, park = w[0];
        (void)park;
        while (w[0] != g) if (stop) return 0;
        int bad = 0;
        for (uint32_t k = n - 1; k > 0; k--) bad |= w[k] != g;
        blocks++; torn += bad;
        InterlockedIncrement(&turn);
    }
    return 0;
}
int main(void)
{
    uint8_t a[256], b[256];
    for (int i = 0; i < 256; i++) { src[i] = (uint8_t)(i * 7 + 1); }
    const uint32_t heads[4] = { 0xFFFFFFFFu, be(0x20A46458u), be(0x00041234u), be(0x20A4645Au) };
    const char* e = getenv("SPU_PUT_HEAD_LAST");
    const int on = !(e && e[0] == '0');
    for (int h = 0; h < 4; h++) for (uint32_t n = 4; n <= 128; n += 4) {
        memset(a, 0xEE, sizeof a); memcpy(a + 16, &heads[h], 4); memcpy(b, a, sizeof a);
        const int did = spu_put_head_last(a + 16, src, n);
        if (did != (on && h < 2 && n > 16)) { printf("BAD head %d size %u: %d\n", h, n, did); return 1; }
        if (!did) memcpy(a + 16, src, n);
        memcpy(b + 16, src, n);
        if (memcmp(a, b, sizeof a)) { printf("BAD bytes head %d size %u\n", h, n); return 1; }
    }
    HANDLE t = CreateThread(NULL, 0, reader, NULL, 0, NULL);
    const ULONGLONG t0 = GetTickCount64();
    uint32_t r = 1;
    while (GetTickCount64() - t0 < 1500) {
        r = r * 1103515245u + 12345u;
        const uint32_t n = 32u + ((r >> 16) % 255u) * 16u;
        const uint32_t g = 0x00010000u + (r >> 8 & 0xFFFFu) * 2u + (gen & 1u ? 0u : 1u);
        for (uint32_t k = 0; k < n / 4; k++) ((uint32_t*)src)[k] = g;
        const uint32_t park = r & 0x100000u ? 0xFFFFFFFFu : be(0x20000000u | 0xA46400u);
        *(volatile uint32_t*)(ring + 128) = park;
        bytes = n; gen = g;
        InterlockedIncrement(&turn);
        for (volatile int z = 0; z < 50; z++) {}
        if (!spu_put_head_last(ring + 128, src, n)) memcpy(ring + 128, src, n);
        while (turn & 1) _mm_pause();
    }
    stop = 1; WaitForSingleObject(t, 1000);
    printf("%lld blocks, %lld with old words\n", blocks, torn);
    return torn ? 2 : 0;
}
'''

with tempfile.TemporaryDirectory() as t:
    p = pathlib.Path(t)
    (p / 'a.c').write_text(SRC)
    (p / 'b.cmd').write_text('@echo off\ncall "%s" >nul\n"C:\\Program Files\\LLVM\\bin\\clang-cl.exe" /nologo /O2 -msse4.1 -Wno-everything a.c\n' % native_w6.find_vs_vcvars())
    r = subprocess.run(['cmd', '/c', str(p / 'b.cmd')], cwd=p, capture_output=True, text=True)
    if r.returncode:
        sys.exit(r.stdout + r.stderr)
    bad = 0
    for value, want in (('0', 2), ('1', 0)):
        r = subprocess.run([str(p / 'a.exe')], capture_output=True, text=True, env=dict(os.environ, SPU_PUT_HEAD_LAST=value))
        ok = r.returncode == want
        bad += not ok
        print('PASS' if ok else 'FAIL', 'SPU_PUT_HEAD_LAST=' + value, 'the fault shows:' if want else 'whole:', r.stdout.strip())
    sys.exit(bad)
