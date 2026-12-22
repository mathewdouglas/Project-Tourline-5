/* The frame-buffer poll park: command count, timer, and the SPU wake.
 * Build: scripts/test/syncwait.py. Does not start the game. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <windows.h>

/* Above 0x10000: the hook treats a low object or list pointer as garbage. */
static uint8_t mem[0x14000];
extern "C" uint8_t* vm_base = mem;

static void be16(uint32_t ea, uint16_t v)
{
    mem[ea] = (uint8_t)(v >> 8);
    mem[ea + 1] = (uint8_t)v;
}
static void be32(uint32_t ea, uint32_t v)
{
    mem[ea] = (uint8_t)(v >> 24);
    mem[ea + 1] = (uint8_t)(v >> 16);
    mem[ea + 2] = (uint8_t)(v >> 8);
    mem[ea + 3] = (uint8_t)v;
}

extern "C" uint32_t vm_read32(uint64_t a)
{
    uint32_t o = (uint32_t)a;
    if (o + 4 > sizeof mem) return 0;
    uint32_t v;
    memcpy(&v, mem + o, 4);
    return _byteswap_ulong(v);
}
extern "C" uint16_t vm_read16(uint64_t a)
{
    uint32_t o = (uint32_t)a;
    if (o + 2 > sizeof mem) return 0;
    uint16_t v;
    memcpy(&v, mem + o, 2);
    return _byteswap_ushort(v);
}

static uint64_t qpc_us(void)
{
    LARGE_INTEGER q, f;
    QueryPerformanceCounter(&q);
    QueryPerformanceFrequency(&f);
    return (uint64_t)(q.QuadPart * 1000000 / f.QuadPart);
}

#include "../../src/gt5p_syncwait.cpp"

static void test_need(void)
{
    memset(mem, 0, sizeof mem);
    const uint32_t base = 0x11000, idx = 0, list = 0x12000;
    be32(base + 0x30, list);
    be16(base + 0x40, 1);                 /* head */
    uint32_t cmd = list + 1u * 8u;
    be16(cmd + 2, 0);
    assert(gt5p_sync_need(base, idx) == 1);

    be16(cmd + 2, 1);
    be16(cmd + 0xA, 0);
    assert(gt5p_sync_need(base, idx) == 2);

    be16(cmd + 0xA, 1);
    be16(cmd + 0x12, 0);
    assert(gt5p_sync_need(base, idx) == 3);
    assert(gt5p_sync_need(base, 9) == 0xFFFFFFFFu);
    puts("sync need: empty, one command, two commands");
}

static void note_when_armed(uint32_t row, uint32_t lane, uint16_t value);

struct ParkRun {
    uint32_t ea, size, need, floor;
    uint64_t usec;
    int rc;
    uint64_t dt;
};

static DWORD WINAPI run_park(LPVOID p)
{
    ParkRun* j = (ParkRun*)p;
    uint64_t t0 = qpc_us();
    j->rc = ps3_syncwait_park(j->ea, j->size, j->need, j->floor, j->usec);
    j->dt = qpc_us() - t0;
    return 0;
}

static void test_park(void)
{
    uint64_t t0 = qpc_us();
    assert(ps3_syncwait_park(0, 0, 0, 0, 2000) == 1);
    uint64_t plain = qpc_us() - t0;
    assert(plain >= 1000 && plain < 15000);
    /* The frame poll asks for 100 us. A coarse timer would turn each recheck
     * into about a millisecond and add that to the frame. */
    uint64_t acc = 0;
    for (int i = 0; i < 20; i++) {
        uint64_t a = qpc_us();
        assert(ps3_syncwait_park(0, 0, 0, 0, 100) == 1);
        acc += qpc_us() - a;
    }
    uint64_t fine = acc / 20;
    assert(fine >= 40 && fine < 2000);

    memset(mem, 0, sizeof mem);
    const uint32_t row = 0x11040;
    for (int i = 1; i < 8; i++) be16(row + (uint32_t)i * 2u, 5);
    be16(row + 2, 0);                              /* one lane behind; min is 0 */
    ParkRun wake = { row, 16, 5, 0, 40000, -1, 0 };
    HANDLE th = CreateThread(NULL, 0, run_park, &wake, 0, NULL);
    note_when_armed(row, row + 2, 5);             /* that lane 0 -> 5, need 5 */
    WaitForSingleObject(th, 2000);
    CloseHandle(th);
    assert(wake.rc == 1 && wake.dt < 10000);

    /* Completion occurred after the sample but before registration.
     * No further store will signal. Use a long deadline to distinguish
     * a notification from the fallback without timing a 100 us sleep. */
    t0 = qpc_us();
    assert(ps3_syncwait_park_ex(row, 16, 5, 0, 40000, 1) == 1);
    assert(qpc_us() - t0 < 40000 && !g_ps3_syncwait_ea);
    t0 = qpc_us();
    assert(ps3_syncwait_dependency(row, 16, 6, 5, 100) == 1);
    assert(qpc_us() - t0 >= 250 && !g_ps3_syncwait_ea);

    for (int i = 1; i < 8; i++) be16(row + (uint32_t)i * 2u, 5);
    ParkRun held = { row, 16, 10, 5, 8000, -1, 0 };
    th = CreateThread(NULL, 0, run_park, &held, 0, NULL);
    note_when_armed(row, row + 4, 9);             /* a faster lane; min stays 5 */
    WaitForSingleObject(th, 2000);
    CloseHandle(th);
    assert(held.rc == 1 && held.dt >= 4000 && held.dt < 20000);
    printf("sync park: timer %llu us, wake %llu us, hold %llu us, 100us avg %llu\n",
           (unsigned long long)plain, (unsigned long long)wake.dt,
           (unsigned long long)held.dt, (unsigned long long)fine);
}

struct HookRun {
    ppu_context* ctx;
    uint64_t usec;
    int rc;
    uint64_t dt;
};

static DWORD WINAPI run_hook(LPVOID p)
{
    HookRun* j = (HookRun*)p;
    uint64_t t0 = qpc_us();
    j->rc = gt5p_usleep_hook(j->ctx, j->usec);
    j->dt = qpc_us() - t0;
    return 0;
}

/* Wait until the hook has published the row, then store one lane. The hook
 * only accepts a sub-millisecond request, so the parker runs on a side thread
 * and this thread writes once that publish is visible. */
static void note_when_armed(uint32_t row, uint32_t lane, uint16_t value)
{
    for (int i = 0; i < 1000000; i++) {
        if (g_ps3_syncwait_ea == row) {
            be16(lane, value);
            ps3_syncwait_note(row, 16);
            return;
        }
        SwitchToThread();
    }
    assert(!"hook did not arm the row");
}

/* The hook path, not only the timer: a lane store that meets the target cuts
 * the wait short. A store that leaves the minimum alone does not. */
static void test_hook_wake(void)
{
    ppu_context ctx;
    memset(&ctx, 0, sizeof ctx);
    ctx.lr = 0x00B95280ull;
    ctx.gpr[30] = 0x10010;
    ctx.gpr[31] = 0;
    memset(mem, 0, sizeof mem);
    be32(0x10010, 0x11000);
    be32(0x11030, 0x12000);
    be16(0x11040, 0);
    be16(0x12002, 1);
    be16(0x1200A, 0);
    for (int i = 1; i < 8; i++) be16(0x11040 + (uint32_t)i * 2u, 0);

    HookRun held_run = { &ctx, 800, -1, 0 };
    HANDLE th = CreateThread(NULL, 0, run_hook, &held_run, 0, NULL);
    note_when_armed(0x11040, 0x11042, 0);      /* min stays 0, need is 1 */
    WaitForSingleObject(th, 2000);
    CloseHandle(th);
    assert(held_run.rc == 1);
    assert(held_run.dt >= 400 && held_run.dt < 15000);

    for (int i = 1; i < 8; i++) be16(0x11040 + (uint32_t)i * 2u, 1);
    be16(0x11042, 0);                              /* one lane behind; min is 0 */
    HookRun woke_run = { &ctx, 800, -1, 0 };
    th = CreateThread(NULL, 0, run_hook, &woke_run, 0, NULL);
    note_when_armed(0x11040, 0x11042, 1);          /* that lane 0 -> 1, need is 1 */
    WaitForSingleObject(th, 2000);
    CloseHandle(th);
    assert(woke_run.rc == 1);
    assert(woke_run.dt < held_run.dt / 2);
    printf("sync hook wake: %llu us, hold %llu us\n",
           (unsigned long long)woke_run.dt, (unsigned long long)held_run.dt);
}

static void test_hook(int off)
{
    ppu_context ctx;
    memset(&ctx, 0, sizeof ctx);
    ctx.lr = 0x00B95280ull;
    ctx.gpr[30] = 0x10000;
    ctx.gpr[31] = 0;
    memset(mem, 0, sizeof mem);
    be32(0x10000, 0x11000);
    be32(0x11030, 0x12000);
    be16(0x11040, 0);          /* head 0 */
    be16(0x12002, 1);          /* one command */
    be16(0x1200A, 0);
    for (int i = 1; i < 8; i++) be16(0x11040 + (uint32_t)i * 2u, 3);

    if (off) {
        uint64_t t0 = qpc_us();
        assert(gt5p_usleep_hook(&ctx, 100) == 0);
        assert(qpc_us() - t0 < 5000);
        puts("sync hook: rollback returns without parking");
        return;
    }
    ctx.lr = 0x111u;
    assert(gt5p_usleep_hook(&ctx, 100) == 0);
    ctx.lr = 0x00B95280ull;
    uint64_t t0 = qpc_us();
    assert(gt5p_usleep_hook(&ctx, 200) == 1);
    uint64_t dt = qpc_us() - t0;
    assert(dt >= 100 && dt < 15000);
    assert(g_ps3_syncwait_ea == 0);
    assert(g_ps3_syncwait_need == 1);
    assert(g_ps3_syncwait_floor == 3);
    if (getenv("PS3_USLEEP_SYNCWAIT") && !strcmp(getenv("PS3_USLEEP_SYNCWAIT"), "3")) {
        /* Same head, longer command list. A cached target would be stale. */
        be16(0x1200A, 1);
        be16(0x12012, 0);
        be16(0x11042, 1);
        assert(gt5p_usleep_hook(&ctx, 100) == 1);
        assert(g_ps3_syncwait_need == 2 && g_ps3_syncwait_floor == 1);
        assert(!g_ps3_syncwait_ea);
    }
    if (getenv("PS3_USLEEP_SYNCWAIT") && getenv("PS3_USLEEP_SYNCWAIT")[0] >= '4') {
        /* Mode 4: event-based wait for 100 us poll with outstanding work.
         * Main thread is the single owner; side thread simulates the SPU store. */
        be16(0x1200A, 1);
        be16(0x12012, 0); /* need = 2 */
        for (int i = 1; i < 8; i++) be16(0x11040 + (uint32_t)i * 2u, 2);
        be16(0x11042, 1); /* one lane behind; floor = 1 < need = 2 */
        /* Early wake when lane completes. */
        struct NoteArgs { uint32_t row, lane; uint16_t val; } na = { 0x11040, 0x11042, 2 };
        HANDLE th = CreateThread(NULL, 0, [](LPVOID p) -> DWORD {
            NoteArgs* a = (NoteArgs*)p;
            note_when_armed(a->row, a->lane, a->val);
            return 0;
        }, &na, 0, NULL);
        uint64_t t_ev = qpc_us();
        assert(gt5p_usleep_hook(&ctx, 100) == 1);
        uint64_t dt_ev = qpc_us() - t_ev;
        WaitForSingleObject(th, 2000);
        CloseHandle(th);
        assert(dt_ev < 10000 && !g_ps3_syncwait_ea);
        /* A second thread must not steal the shared event. */
        HookRun other = { &ctx, 100, -1, 0 };
        th = CreateThread(NULL, 0, run_hook, &other, 0, NULL);
        WaitForSingleObject(th, 2000);
        CloseHandle(th);
        assert(other.rc == 0);
        /* Bounded 1 ms timeout when unobserved. */
        be16(0x11042, 1);
        uint64_t tw = qpc_us();
        assert(gt5p_usleep_hook(&ctx, 100) == 1);
        uint64_t dtw = qpc_us() - tw;
        assert(dtw >= (getenv("PS3_USLEEP_SYNCWAIT")[0] == '5' ? 200u : 400u) && dtw < 20000 && !g_ps3_syncwait_ea);
        printf("sync event mode %s: wake %llu us, timeout %llu us\n", getenv("PS3_USLEEP_SYNCWAIT"),
               (unsigned long long)dt_ev, (unsigned long long)dtw);
    }
    puts("sync hook: other callers spin; this poll parks on the row");
}

/* A second translation unit's copy of the weak wait state must link. */
extern "C" int syncwait_link_tu(void);

int main(int argc, char** argv)
{
    assert(argc == 2);
    assert(syncwait_link_tu() == 1);
    if (!strcmp(argv[1], "need")) test_need();
    else if (!strcmp(argv[1], "park")) { test_need(); test_park(); test_hook(0); test_hook_wake(); }
    else if (!strcmp(argv[1], "dependency")) { test_hook(0); test_hook_wake(); }
    else if (!strcmp(argv[1], "event")) test_hook(0);
    else if (!strcmp(argv[1], "off")) test_hook(1);
    else return 2;
    return 0;
}
