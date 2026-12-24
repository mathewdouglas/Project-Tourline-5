/* Stress for spu_coh_event_ack (runtime/spu/spu_coherency.c); built and run by event_ack.py.
 * event_ack MODE SECONDS: 0 all 64 stripes, 1 the context's own, 2 no lock at all (must be caught). */
#include "spu_coherency.c"
#include <process.h>
#include <string.h>
uint8_t* vm_base;
int g_resv_store_active;
void spu_ch_wake(spu_context* c) { (void)c; }
SPU_THREAD_LOCAL uint32_t g_spu_pch[8]; SPU_THREAD_LOCAL unsigned g_spu_pch_n;   /* tracing the notify can do; off here */
volatile int g_tl_on; void ps3_tl_rec(char k, uint32_t a, uint32_t b) { (void)k; (void)a; (void)b; }
enum { LINES = 6, SPUS = 5, PPUS = 3, LR = 0x400 };
static volatile uint32_t seq[LINES];
static volatile long stop, lost, stale, dead, acks, events;
static int mode;
static uint32_t line_ea(unsigned l) { return 0x10000u + l * 128u * (l & 1 ? 1u : 65u); }     /* some share a stripe */
static uint32_t rnd(uint32_t* s) { *s ^= *s << 13; *s ^= *s >> 17; return *s ^= *s << 5; }
static void ack(spu_context* c)
{
    if (mode == 2) __atomic_fetch_and(&c->event_status, ~(uint32_t)LR, __ATOMIC_ACQ_REL);
    else spu_coh_event_ack(c, LR);
}
static unsigned __stdcall spu(void* a)
{
    uint32_t r = 77u + 1001u * (uint32_t)(uintptr_t)a;
    spu_context* c = calloc(2, sizeof *c); int use = 0; long na = 0, ne = 0;
    while (!stop) {
        spu_context* x = c + use;
        const unsigned l = rnd(&r) % LINES; const uint32_t ea = line_ea(l);
        spu_lockline_lock_ea(ea);
        spu_coh_reserve(x, ea); const uint32_t s = seq[l]; x->resv_ea = ea; x->resv_valid = 1;
        spu_lockline_unlock_ea(ea);
        if (rnd(&r) & 1) continue;                      /* another line before the acknowledge */
        ack(x); na++;
        for (int k = 0; k < 4; k++) {
            spu_lockline_lock_ea(ea);
            const int moved = seq[l] != s, ev = (__atomic_load_n(&x->event_status, __ATOMIC_ACQUIRE) & LR) != 0;
            spu_lockline_unlock_ea(ea);
            if (!moved && ev) { _InterlockedIncrement(&stale); break; }
            if (moved) { ne++; break; }
            for (unsigned w = rnd(&r) % 200; w; w--) _mm_pause();
        }
        /* moved: the event is only a must if the write came after the acknowledge. Reserve, acknowledge, and
         * then look for a write seen with no event at all: */
        spu_lockline_lock_ea(ea); spu_coh_reserve(x, ea); const uint32_t s2 = seq[l]; spu_lockline_unlock_ea(ea);
        const uint32_t s3 = seq[l]; ack(x);
        for (unsigned w = rnd(&r) % 400; w; w--) _mm_pause();
        spu_lockline_lock_ea(ea);
        const uint32_t s4 = seq[l]; const int ev = (__atomic_load_n(&x->event_status, __ATOMIC_ACQUIRE) & LR) != 0;
        const uint32_t m = 1; int held = spu_coh_has_resv(x, ea) && x->resv_ea == ea; (void)m;
        spu_lockline_unlock_ea(ea);
        if (s4 == s2 && (!held || ev)) _InterlockedIncrement(&stale);
        if (s4 != s2 && held) _InterlockedIncrement(&lost);         /* the reservation outlived a write */
        if (s3 == s2 && s4 != s2 && !ev) {                          /* perhaps written during the acknowledge */
            spu_lockline_lock_ea(ea); spu_coh_reserve(x, ea); const uint32_t t = seq[l]; spu_lockline_unlock_ea(ea);
            for (unsigned w = 0; seq[l] == t && w < 100000 && !stop; w++) _mm_pause();
            spu_lockline_lock_ea(ea);
            if (seq[l] != t && !(__atomic_load_n(&x->event_status, __ATOMIC_ACQUIRE) & LR)) _InterlockedIncrement(&lost);
            spu_lockline_unlock_ea(ea);
        }
        if (!(rnd(&r) & 63)) {                                      /* a job ends, its context is gone */
            spu_coh_unregister(x); x->event_status = 0xDDDDDDDDu & ~(uint32_t)LR;
            use ^= 1; memset(c + use, 0, sizeof *c);
            for (unsigned w = rnd(&r) % 2000; w; w--) _mm_pause();
            if (x->event_status != (0xDDDDDDDDu & ~(uint32_t)LR)) _InterlockedIncrement(&dead);
        }
    }
    spu_coh_unregister(c); spu_coh_unregister(c + 1);
    _InterlockedExchangeAdd(&acks, na); _InterlockedExchangeAdd(&events, ne);
    return 0;
}
static unsigned __stdcall ppu(void* a)
{
    uint32_t r = 5u + 9973u * (uint32_t)(uintptr_t)a;
    while (!stop) {
        const unsigned l = rnd(&r) % LINES; const uint32_t ea = line_ea(l);
        spu_lockline_lock_ea(ea);
        seq[l]++; if (spu_coh_is_reserved(ea)) spu_coh_notify_write(ea);
        spu_lockline_unlock_ea(ea);
        for (unsigned w = rnd(&r) % 300; w; w--) _mm_pause();
    }
    return 0;
}
int main(int n, char** v)
{
    mode = atoi(v[1]); const int secs = n > 2 ? atoi(v[2]) : 5;
    _putenv(mode == 0 ? "SPU_COH_ACK_STRIPES=0" : "SPU_COH_ACK_STRIPES=1");
    HANDLE h[SPUS + PPUS];
    /* one acknowledge on its own, for the price */
    { spu_context* c = calloc(1, sizeof *c); spu_coh_reserve(c, 0x10000u); LARGE_INTEGER f, a, b;
      QueryPerformanceFrequency(&f); QueryPerformanceCounter(&a);
      for (int i = 0; i < 200000; i++) ack(c);
      QueryPerformanceCounter(&b); spu_coh_unregister(c);
      printf("mode %d: %.0f ns an acknowledge\n", mode, (double)(b.QuadPart - a.QuadPart) * 1e9 / (double)f.QuadPart / 200000.0); }
    for (int i = 0; i < SPUS; i++) h[i] = (HANDLE)_beginthreadex(0, 0, spu, (void*)(uintptr_t)(i + 1), 0, 0);
    for (int i = 0; i < PPUS; i++) h[SPUS + i] = (HANDLE)_beginthreadex(0, 0, ppu, (void*)(uintptr_t)(i + 1), 0, 0);
    Sleep((DWORD)secs * 1000); stop = 1;
    WaitForMultipleObjects(SPUS + PPUS, h, TRUE, 10000);
    printf("mode %d: %ld acknowledges, %ld events, lost %ld, stale %ld, written after the end %ld\n", mode, acks, events, lost, stale, dead);
    return lost || stale || dead;
}
