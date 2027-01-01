/* The real sys_lwcond waits (runtime/ppu/ppu_sysprx.cpp, force-included by lwcond_pump_wake.py) with PS3_LWCOND_PUMP_WAKE:
 * many guest threads wait, others raise GCM handlers and send signals at random moments. Checked: every handler is delivered
 * soon though no thread ever calls in by itself, no signal is lost, a wait with a time limit still ends, and nobody polls.
 * argv[1]: the switch's value (the looks for handlers are counted for 1 and 0). */
#include <assert.h>
#include <atomic>
#include <thread>
#include <vector>
extern "C" __declspec(dllimport) unsigned __stdcall timeBeginPeriod(unsigned);

static uint8_t g_mem[1u << 20];
static std::atomic<long> g_looks, g_delivered, g_late; static std::atomic<long long> g_raised_at, g_worst;
static volatile LONG g_pumping;
static long long now_us() { LARGE_INTEGER q, f; QueryPerformanceCounter(&q); QueryPerformanceFrequency(&f); return q.QuadPart * 1000000 / f.QuadPart; }
static void raised() { void (*f)(void) = g_ps3_gcm_raised; if (f) f(); }
extern "C" {
volatile int g_ps3_ab = -1;
uint8_t* vm_base = g_mem;
uint32_t vm_read32(uint64_t a)
{ const uint8_t* p = g_mem + a; return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
uint64_t vm_read64(uint64_t a) { return (uint64_t)vm_read32(a) << 32 | vm_read32(a + 4); }
void vm_write32(uint64_t a, uint32_t v)
{ uint8_t* p = g_mem + a; p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
void vm_write64(uint64_t a, uint64_t v) { vm_write32(a, (uint32_t)(v >> 32)); vm_write32(a + 4, (uint32_t)v); }
uint8_t vm_read8(uint64_t a) { return g_mem[a]; }
void vm_write8(uint64_t a, uint8_t v) { g_mem[a] = v; }
void ps3_hle_register_ctx(uint32_t, const char*, void (*)(ppu_context*)) {}
void ppu_tls_set_template(uint32_t, uint32_t, uint32_t) {}
volatile long long g_gcm_ref_pub_count;
unsigned long long ppu_thread_cpu_us(unsigned) { return 0; }
unsigned ppu_thread_prof_pc(unsigned) { return 0; }
/* as ppu_gcm_pump in libs/video/cellGcmSys.c: one thread at a time, who comes meanwhile is turned away */
void ps3_gcm_pump_if_present(void)
{
    g_looks++;
    if (!g_gcm_pending && !g_gcm_user_pending) return;
    if (InterlockedCompareExchange(&g_pumping, 1, 0)) return;
    const long p = InterlockedExchange(&g_gcm_pending, 0);
    if (p) {
        const long long d = now_us() - g_raised_at; long long w = g_worst; while (d > w && !g_worst.compare_exchange_weak(w, d)) {}
        if (rand() % 4 == 0) Sleep(1);                     /* a handler that takes its time */
        g_delivered++;
    }
    InterlockedExchange(&g_pumping, 0);
    if (g_gcm_pending || g_gcm_user_pending) raised();
}
}

static int32_t call(void (*fn)(ppu_context*), uint32_t tid, uint64_t r3, uint64_t r4)
{
    ppu_context c; memset(&c, 0, sizeof c);
    c.thread_id = tid; c.gpr[3] = r3; c.gpr[4] = r4;
    fn(&c);
    return (int32_t)c.gpr[3];
}

enum { N = 24 };
static uint32_t M(int i) { return 0x8000 + i * 0x40; }
static uint32_t C(int i) { return 0xA000 + i * 0x40; }
static int g_work[N]; static bool g_stop;                   /* under the guest mutex, as a game would */
static std::atomic<long> g_done;

int main(int argc, char** argv)
{
    const int on = argc > 1 ? atoi(argv[1]) : 1; timeBeginPeriod(1);
    vm_write32(0x9F00, 2);
    for (int i = 0; i < N; i++) { assert(call(sys_lwmutex_create, 1, M(i), 0x9F00) == 0); vm_write64(C(i), M(i)); }
    std::vector<std::thread> t;
    for (int i = 0; i < N; i++) t.emplace_back([i] {
        const uint32_t me = 100 + i;
        call(sys_lwmutex_lock, me, M(i), 0);
        for (;;) {
            while (!g_work[i] && !g_stop) call(sys_lwcond_wait, me, C(i), i % 5 == 4 ? 3000 : 0);
            if (!g_work[i]) break;
            g_done += g_work[i]; g_work[i] = 0;
        }
        call(sys_lwmutex_unlock, me, M(i), 0);
    });
    Sleep(50); g_looks = 0;
    const long long t0 = now_us(); long raises = 0, sent = 0;
    std::thread sig([&] { unsigned s = 7;                       /* half of the threads get work, the rest only ever wait */
        while (now_us() - t0 < 4000000) { s = s * 1103515245 + 12345; const int i = (s >> 16) % (N / 2);
            call(sys_lwmutex_lock, 50, M(i), 0); g_work[i]++; sent++; call(sys_lwcond_signal, 50, C(i), 0); call(sys_lwmutex_unlock, 50, M(i), 0);
            if ((s >> 8) % 3 == 0) Sleep(1); else for (volatile int k = 0; k < 20000; k++) {} } });
    unsigned r = 3;
    while (now_us() - t0 < 4000000) {                        /* a handler about every millisecond, each waits for the last one */
        g_raised_at = now_us(); InterlockedOr(&g_gcm_pending, 1); raises++; raised();
        const long long a = now_us(); while (g_gcm_pending && now_us() - a < 1000000) SwitchToThread();
        if (g_gcm_pending) { printf("a handler was not delivered within a second\n"); return 1; }
        r = r * 1103515245 + 12345; if ((r >> 16) % 2) Sleep(1);
    }
    sig.join(); const long looks = g_looks;
    for (int k = 0; k < 2000 && g_done != sent; k++) Sleep(1);
    printf("switch %d: %ld handlers, the slowest after %.1f ms, %ld looks for them; %ld of %ld pieces of work done\n",
           on, raises, g_worst / 1000.0, looks, (long)g_done, sent);
    assert(g_done == sent);
    if (on) { assert(g_worst < 60000); assert(looks < raises * 4 + N * 4 * 5 + 5 * 1600); }   /* five waits end every 3 ms by themselves */
    const long long b = now_us(); call(sys_lwmutex_lock, 60, M(0), 0);
    const int32_t rc = [&] { vm_write64(0xB000, M(0)); return call(sys_lwcond_wait, 60, 0xB000, 30000); }();
    const long long w = now_us() - b; call(sys_lwmutex_unlock, 60, M(0), 0);
    assert(rc == (int32_t)0x8001000B && w > 15000 && w < 200000);   /* a time limit still ends the wait */
    for (int i = 0; i < N; i++) { call(sys_lwmutex_lock, 50, M(i), 0); g_stop = true; call(sys_lwcond_signal_all, 50, C(i), 0); call(sys_lwmutex_unlock, 50, M(i), 0); }
    for (auto& x : t) x.join();
    assert(!g_lwc_all);
    fflush(stdout); return 0;
}
