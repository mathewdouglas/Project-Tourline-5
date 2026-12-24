/* The frame thread waits for ever for one job's "done" word (a race start, seen with GT5P_CAR_GATE).
 *
 * The object at r3 of 0x00A7F82C owns a job record (+0xD4). 0x00A85758 writes 0 to the record's word
 * at +0x248 (a second kind of job: +0x24C), puts the job in a list of workload 0 to 3, and the job ends
 * by writing the word (4 bytes, fenced). The frame thread asks 0x00A7F82C until the word is not 0.
 *
 * GT5P_DONE_WATCH=1 keeps the last submits and every SPU write over those words, and prints them for
 * the record that is waited for longer than 300 ms. Off by default; nothing else changes. */
#include "ppu_context.h"
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern "C" {
extern uint8_t* vm_base;
int cellSpurs_cur_tid_wid(void);
extern void (*g_spu_put_hook)(uint32_t ea, uint32_t size);
}
namespace {
uint32_t rd32(uint32_t a) { uint32_t v; memcpy(&v, vm_base + a, 4); return _byteswap_ulong(v); }
bool on() { static const bool v = [] { const char* e = getenv("GT5P_DONE_WATCH"); return e && *e == '1'; }(); return v; }
double now_ms() { static LARGE_INTEGER f; LARGE_INTEGER q; if (!f.QuadPart) QueryPerformanceFrequency(&f); QueryPerformanceCounter(&q); return (double)q.QuadPart * 1000.0 / (double)f.QuadPart; }
struct Ev { double t; char kind; uint32_t rec, ea, size, val; int wid; unsigned tid; };
const uint32_t kEv = 8192;
Ev s_ev[kEv]; volatile LONG s_n;
uint32_t s_rec[256]; volatile LONG s_recs;
void (*s_next)(uint32_t, uint32_t);
void note(char k, uint32_t rec, uint32_t ea, uint32_t size, uint32_t val)
{
    Ev& e = s_ev[(uint32_t)(InterlockedIncrement(&s_n) - 1) % kEv];
    e = Ev{ now_ms(), k, rec, ea, size, val, cellSpurs_cur_tid_wid(), (unsigned)GetCurrentThreadId() };
}
void put_hook(uint32_t ea, uint32_t size)
{
    if (s_next) s_next(ea, size);
    const LONG n = s_recs;
    for (LONG i = 0; i < n; i++) {
        const uint32_t w = s_rec[i] + 0x248u;
        if (ea < w + 8u && ea + size > w) note('P', s_rec[i], ea, size, rd32(w));
    }
}
void hexdump(const char* what, uint32_t a, uint32_t n)
{
    for (uint32_t i = 0; i < n; i += 32u) {
        fprintf(stderr, "[done-watch]   %s+%03X:", what, i);
        for (uint32_t k = 0; k < 32u; k += 4u) fprintf(stderr, " %08X", rd32(a + i + k));
        fprintf(stderr, "\n");
    }
}
}

/* 0x00A85758: r3 the record, r4 the job's arguments (halfword 0: the kind). */
extern "C" int gt5p_done_submit(void* vc)
{
    if (!on()) return 0;
    const ppu_context* c = (const ppu_context*)vc;
    const uint32_t rec = (uint32_t)c->gpr[3], arg = (uint32_t)c->gpr[4];
    LONG i = 0; while (i < s_recs && s_rec[i] != rec) i++;
    if (i == s_recs && i < 256) {
        s_rec[i] = rec; InterlockedIncrement(&s_recs);
        if (!i) { s_next = g_spu_put_hook; g_spu_put_hook = put_hook; fprintf(stderr, "[done-watch] on\n"); }
    }
    note('S', rec, arg, rd32(arg) >> 16, rd32(rec + 0x248u));
    return 0;
}
/* 0x00A7F82C: r3 the object. */
extern "C" int gt5p_done_poll(void* vc)
{
    if (!on()) return 0;
    static uint32_t obj; static double t0; static int shown;
    const uint32_t o = (uint32_t)((const ppu_context*)vc)->gpr[3], rec = rd32(o + 0xD4u);
    if (!rec || rd32(rec + 0x248u)) { t0 = 0; return 0; }
    const double t = now_ms();
    if (o != obj || !t0) { obj = o; t0 = t; return 0; }
    if (t - t0 < 300.0 || shown >= 3) return 0;
    shown++;
    fprintf(stderr, "[done-watch] object %08X waits for record %08X since %.0f ms, words %08X %08X\n", o, rec, t - t0, rd32(rec + 0x248u), rd32(rec + 0x24Cu));
    hexdump("object", o, 0xE0u); hexdump("record", rec, 0x260u);
    const uint32_t q = rd32(rec + 0x2Cu);
    if (q >= 0x10000u && q < 0xD0000000u) { hexdump("queue", q, 0x100u); }
    const LONG n = s_n;
    for (LONG i = n > (LONG)kEv ? n - (LONG)kEv : 0; i < n; i++) {
        const Ev& e = s_ev[(uint32_t)i % kEv];
        if (e.rec == rec && t - e.t < 4000.0) fprintf(stderr, "[done-watch]   -%.3f ms %c ea %08X size/kind %X word %08X wid %d tid %u\n", t - e.t, e.kind, e.ea, e.size, e.val, e.wid, e.tid);
    }
    t0 = t;
    return 0;
}
