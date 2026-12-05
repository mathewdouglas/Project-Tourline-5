/* Private, observation-only engine: scripts/diag/w6_sched.py.
 * No production build entry. GT5P_W6_SCHED=<prefix> waits for <prefix>.arm,
 * records 400 ms, then writes <prefix>.bin. Unset: hooks return immediately.
 * Fixed records, no hot-path locks, formatting, allocation or guest EA reads.
 */
#include <windows.h>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "spu_context.h"
extern "C" {
volatile LONG w6sched_on = 0;
void w6sched_emit(uint32_t kind, const uint32_t* p, uint32_t n);
void w6sched_lane(uint32_t ea, uint32_t gen, uint32_t lane);
void w6sched_manager(spu_context* ctx, uint32_t pc);
}
namespace {
struct Record { uint64_t qpc; uint32_t tid, kind, n, seq; uint32_t p[56]; };
static_assert(sizeof(Record) == 248, "file format");
constexpr unsigned cap = 65536; // 15.5 MiB, private until process exit
Record* rows;
std::atomic<unsigned> used{0}, dropped{0}, active{0};
thread_local uint32_t tls_ea, tls_gen, tls_lane = ~0u;
thread_local uint32_t retire_key[4];
char prefix[MAX_PATH];
uint64_t now() { LARGE_INTEGER q; QueryPerformanceCounter(&q); return q.QuadPart; }
DWORD WINAPI timer(void*) {
    // External trigger is created only after the race milestone. No game polling.
    char path[MAX_PATH + 8]; snprintf(path, sizeof path, "%s.arm", prefix);
    unsigned waited = 0;
    while (GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES && waited++ < 30000) Sleep(10);
    if (waited >= 30000) { fprintf(stderr, "[w6sched] trigger timeout\n"); return 0; }
    LARGE_INTEGER freq; QueryPerformanceFrequency(&freq);
    const uint64_t q0 = now();
    InterlockedExchange(&w6sched_on, 1);
    Sleep(400);
    InterlockedExchange(&w6sched_on, 0);
    const uint64_t q1 = now();
    unsigned waits = 0;
    while (active.load(std::memory_order_seq_cst) && waits++ < 2000) Sleep(1);
    if (active.load(std::memory_order_seq_cst)) {
        fprintf(stderr, "[w6sched] INVALID quiesce timeout; retained buffer\n"); return 0;
    }
    snprintf(path, sizeof path, "%s.bin", prefix);
    FILE* f = fopen(path, "wb");
    if (!f) { fprintf(stderr, "[w6sched] output open failed\n"); return 0; }
    const uint64_t header[8] = {0x3144454843533657ull, (uint64_t)freq.QuadPart, q0, q1,
        used.load(), dropped.load(), waits, sizeof(Record)};
    const unsigned count = used.load() < cap ? used.load() : cap;
    bool ok = fwrite(header, sizeof header, 1, f) == 1 && fwrite(rows, sizeof(Record), count, f) == count;
    ok = fclose(f) == 0 && ok;
    fprintf(stderr, "[w6sched] %s records=%u dropped=%u quiesce_waits=%u window_ms=%.3f\n",
        ok ? "wrote" : "WRITE_FAILED", count, dropped.load(), waits, 1000.0*(q1-q0)/freq.QuadPart);
    return 0;
}
struct Init {
    Init() {
        const char* e = getenv("GT5P_W6_SCHED");
        if (!e || !*e || strlen(e) >= MAX_PATH) return;
        strcpy(prefix, e);
        rows = (Record*)calloc(cap, sizeof(Record));
        if (!rows) { fprintf(stderr, "[w6sched] allocation failed\n"); return; }
        for (size_t i=0; i<cap*sizeof(Record); i+=4096) ((volatile char*)rows)[i]=0;
        HANDLE h = CreateThread(nullptr, 0, timer, nullptr, 0, nullptr);
        if (h) CloseHandle(h);
    }
} init;
uint32_t be(spu_context* c, unsigned p) { uint32_t v; memcpy(&v, c->ls+p, 4); return _byteswap_ulong(v); }
}
void w6sched_emit(uint32_t kind, const uint32_t* p, uint32_t n) {
    active.fetch_add(1, std::memory_order_seq_cst);
    if (InterlockedCompareExchange(&w6sched_on, 0, 0)) {
        const unsigned i = used.fetch_add(1, std::memory_order_relaxed);
        if (i < cap && n <= 56) {
            Record& r = rows[i]; r.qpc = now(); r.tid = GetCurrentThreadId();
            r.kind=kind; r.n=n; r.seq=i; memcpy(r.p,p,n*4);
        } else dropped.fetch_add(1, std::memory_order_relaxed);
    }
    active.fetch_sub(1, std::memory_order_seq_cst);
}
void w6sched_lane(uint32_t ea, uint32_t gen, uint32_t lane) {
    tls_ea=ea; tls_gen=gen; tls_lane=lane;
}
void w6sched_manager(spu_context* c, uint32_t pc) {
    if (!w6sched_on || tls_lane == ~0u) return;
    // All bytes are already in this context's LS/registers; never re-read guest EA.
    uint32_t p[56] = {tls_ea,tls_gen,tls_lane,pc,be(c,0x1330),be(c,0x13F0)};
    for (unsigned i=0;i<32;i++) p[6+i]=be(c,0x80+4*i);
    const unsigned regs[] = {3,4,5,52,54,55,56,57,60,62,66,68,69,70};
    for (unsigned i=0;i<14;i++) p[38+i]=c->gpr[regs[i]]._u32[0];
    p[52]=c->gpr[3]._u32[1]; p[53]=c->gpr[3]._u32[2]; p[54]=c->gpr[3]._u32[3];
    p[55]=be(c,0x12A0);
    if (pc==0x342C) {
        const uint32_t a=c->gpr[81]._u32[0]+c->gpr[0]._u32[0];
        memset(retire_key,0,sizeof retire_key);
        if (a>=0x1440 && a<=0x1480 && !(a&31)) {
            retire_key[0]=be(c,a);retire_key[1]=be(c,a+8);
            retire_key[2]=be(c,a+12);retire_key[3]=c->gpr[0]._u32[0]/32;
        }
    }
    if (pc==0x342C || pc==0x34B9 || pc==0x2560 || pc==0x25E8 || pc==0x355C)
        memcpy(p+52,retire_key,sizeof retire_key);
    w6sched_emit('M',p,56);
    if (pc==0x355C) memset(retire_key,0,sizeof retire_key);
}
