/* The memory of kept car parts (src/gt5p_native_carstore.h) under several threads: whoever has said that a part is used reads that
 * part, and no other, for the next CS_AGE pictures. Built and run by car_keep_store.py. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include <immintrin.h>
#include "../../libs/video/rsx_kept.h"
static uint8_t* vm_base;
static uint8_t* base;
int rsx_kept_open(void) { return 1; }
int rsx_kept_commit(uint32_t at, uint32_t size) { return VirtualAlloc(base + at, size, MEM_COMMIT, PAGE_READWRITE) != NULL; }
static inline void ck_lock(volatile long* l)
{
    for (uint32_t n = 0; _InterlockedExchange(l, 1); ) while (*l) { if (++n & 255u) _mm_pause(); else SwitchToThread(); }
}
static inline void ck_unlock(volatile long* l) { _InterlockedExchange(l, 0); }
#include "gt5p_native_carstore.h"

#define PARTS 4096
typedef struct { uint32_t page, words; long gen; } Part;
static Part s_part[PARTS];
static volatile long s_lock[PARTS], s_clock = 1000, s_stop;
static volatile long long s_made, s_full, s_gone, s_read, s_late, s_bad;

static DWORD WINAPI worker(void* arg)
{
    uint64_t x = 88172645463325252ull * ((uint64_t)(uintptr_t)arg + 1u);
    while (!s_stop) {
        x ^= x << 13; x ^= x >> 7; x ^= x << 17;
        const uint32_t i = (uint32_t)(x >> 8) % ((x >> 40) % 4u ? 300u : PARTS);        /* some come often, most seldom */
        ck_lock(&s_lock[i]); Part p = s_part[i]; ck_unlock(&s_lock[i]);
        uint32_t now = (uint32_t)s_clock;
        if (!p.gen || !cs_use(p.page, p.gen, now)) {
            if (p.gen) _InterlockedIncrement64(&s_gone);
            p.words = 200u + (uint32_t)(x >> 20) % 9000u;
            now = (uint32_t)s_clock;
            if (!cs_new(p.words * 4u, now, &p.page, &p.gen)) { _InterlockedIncrement64(&s_full); SwitchToThread(); continue; }
            uint32_t* w = (uint32_t*)(base + (p.page << 12));
            for (uint32_t k = 0; k < p.words; k++) w[k] = (uint32_t)p.gen;
            _InterlockedIncrement64(&s_made);
            ck_lock(&s_lock[i]); s_part[i] = p; ck_unlock(&s_lock[i]);
        }
        for (int again = 0; again < 3; again++) {
            const uint32_t* w = (const uint32_t*)(base + (p.page << 12));
            uint32_t other = 0;
            for (uint32_t k = 0; k < p.words; k++) other |= w[k] ^ (uint32_t)p.gen;
            _ReadWriteBarrier();
            if ((uint32_t)s_clock - now >= CS_AGE) { _InterlockedIncrement64(&s_late); break; }
            if (other) _InterlockedIncrement64(&s_bad); else _InterlockedIncrement64(&s_read);
            for (int d = 0; d < 200; d++) _mm_pause();
        }
    }
    return 0;
}

int main(void)
{
    base = VirtualAlloc(NULL, RSX_KEPT_SIZE, MEM_RESERVE, PAGE_READWRITE);
    vm_base = base - RSX_KEPT_EA; (void)vm_base;
    if (!base || !cs_init()) return 2;
    HANDLE t[6];
    for (int i = 0; i < 6; i++) t[i] = CreateThread(NULL, 0, worker, (void*)(intptr_t)(i + 1), 0, NULL);
    const ULONGLONG end = GetTickCount64() + 10000;
    while (GetTickCount64() < end) { Sleep(1); _InterlockedIncrement(&s_clock); }
    s_stop = 1;
    WaitForMultipleObjects(6, t, TRUE, INFINITE);
    /* the parts cover the memory without a gap */
    uint32_t p = 0;
    while (p < s_cs_open && s_cs[p].len) p += s_cs[p].len;
    printf("%lld read, %lld wrong, %lld too late to say; %lld made, %lld given away, %lld found gone, %lld without room; %u MB, %s\n", s_read, s_bad, s_late, s_made, s_cs_given, s_gone, s_full,
           s_cs_open >> 8, p == s_cs_open ? "no gap" : "A GAP");
    return s_bad || p != s_cs_open || !s_read || !s_cs_given;
}
