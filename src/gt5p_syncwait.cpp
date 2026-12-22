/* Park GT5 2.11's frame-buffer poll instead of spinning in usleep(100).
 *
 * func_00B95248 (gFKsE, before the graphics buffers swap) calls func_00B99444
 * and, while that returns 0, sys_timer_usleep(100). The check is the other
 * buffer's SPU lanes: the lowest progress halfword at row+2..+0xE has not
 * reached the row's head plus the queued 8-byte commands. On Windows that
 * usleep is a QPC yield-spin, so the frame thread held a core for the whole
 * wait (about 5,000 sleeps a second in a 2.11 race opening).
 *
 * The hook parks on a high-resolution timer for the same 100 us and publishes
 * the row. An SPU store into the row wakes the thread only when the lane
 * minimum moves up and meets the target, which is the moment the poll is
 * over. PS3_USLEEP_SYNCWAIT=0 keeps the spin. =2 parks but does not wake
 * early. =4 waits on the event alone, 1 ms at most; =5 the same with a 300 us
 * high-resolution limit. Other usleep callers are unchanged. 01.04 does not install it.
 */
#include "syncwait.h"
#include "ppu_context.h"

#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>

#ifndef GT5P_SYNCWAIT_LR
#define GT5P_SYNCWAIT_LR 0
#endif

extern "C" uint32_t vm_read32(uint64_t a);
extern "C" uint16_t vm_read16(uint64_t a);

/* Same count func_00B99444 walks: a zero size at the first command means the
 * queue is empty (need = head). Otherwise each following command-size
 * halfword, including the terminating zero, adds one, so the total is the
 * number of commands. 0xFFFFFFFF: do not wake early. */
extern "C" uint32_t gt5p_sync_need(uint32_t base, uint32_t idx)
{
    uint32_t row, list, cmd, head, n, p;
    if (idx > 7u) return 0xFFFFFFFFu;
    row = base + (idx << 4) + 0x40u;
    if (row < base) return 0xFFFFFFFFu;
    list = vm_read32(base + (idx << 2) + 0x30u);
    if (list < 0x10000u) return 0xFFFFFFFFu;
    head = vm_read16(row);
    cmd = list + head * 8u;
    if (cmd < list) return 0xFFFFFFFFu;
    if (vm_read16(cmd + 2u) == 0) return head;
    n = 0;
    p = cmd + 0xAu;
    for (;;) {
        uint16_t h = vm_read16(p);
        n++;
        p += 8u;
        if (h == 0) break;
        if (n >= 2048u) return 0xFFFFFFFFu;
    }
    return head + n;
}

static uint32_t sync_floor(uint32_t row)
{
    uint32_t m = 0xFFFFu;
    for (int i = 1; i < 8; i++) {
        uint32_t h = vm_read16(row + (uint32_t)i * 2u);
        if (h < m) m = h;
    }
    return m;
}

#ifdef _WIN32
/* The lifted 02.11 loop checks more than the progress row. Only replace
 * the sleep between its checks. The row is a wake condition, never an
 * authorization to swap buffers. Allow only one waiter on the shared event. */
static int wait_for_progress(uint32_t obj, uint32_t base, uint32_t row,
                             uint32_t head, uint32_t need, uint32_t floor, int fine)
{
    static thread_local unsigned wakes, timeouts, changed, missed;
    HANDLE event = (HANDLE)g_ps3_syncwait_event;
    if (!event) {
        event = CreateEventW(NULL, FALSE, FALSE, NULL);
        if (!event) return 0;
        g_ps3_syncwait_event = event;
    }
    ResetEvent(event);
    g_ps3_syncwait_need = need;
    g_ps3_syncwait_floor = floor;
    g_ps3_syncwait_end = row + 16;
    MemoryBarrier();
    g_ps3_syncwait_ea = row;
    MemoryBarrier();
    /* Close the lost-notification window, including row recycling. */
    DWORD rc = WAIT_OBJECT_0;
    if (vm_read32(obj) != base || vm_read16(row) != head || sync_floor(row) >= need) {
        ++changed;
    } else {
        /* Unobserved stores or a replaced command list must not deadlock.
         * Keep the fallback at 1 ms so unobserved waits don't stall capped
         * or 4-CPU frames while avoiding SetWaitableTimer syscall overhead. */
        static thread_local HANDLE timer;
        if (fine && !timer)
            timer = CreateWaitableTimerExW(NULL, NULL, 0x00000002 /* high resolution */, TIMER_ALL_ACCESS);
        LARGE_INTEGER due;
        due.QuadPart = -3000;   /* 300 us: Windows' millisecond waits held capped frames 1-2 ms */
        if (fine && timer && SetWaitableTimer(timer, &due, 0, NULL, NULL, FALSE)) {
            HANDLE hs[2] = {event, timer};
            rc = WaitForMultipleObjects(2, hs, FALSE, INFINITE);
            if (rc == WAIT_OBJECT_0 + 1) rc = WAIT_TIMEOUT;
        } else {
            rc = WaitForSingleObject(event, 1);
        }
        if (rc == WAIT_OBJECT_0) ++wakes;
        else if (rc == WAIT_TIMEOUT) {
            ++timeouts;
            /* The row was done but nothing woke this thread: a store the note does not see. */
            if (vm_read32(obj) == base && vm_read16(row) == head && sync_floor(row) >= need) ++missed;
        }
    }
    g_ps3_syncwait_ea = 0;
    const unsigned calls = wakes + timeouts + changed;
    if (calls == 1 || !(calls & 4095))
        fprintf(stderr, "[sync-event] wakes=%u timeout=%u (row already done %u) changed=%u\n", wakes, timeouts, missed, changed);
    return rc == WAIT_OBJECT_0 || rc == WAIT_TIMEOUT;
}
#endif

static int gt5p_usleep_hook(void* vctx, uint64_t usec)
{
    static int mode = -1;
    static thread_local int have;
    static thread_local uint32_t obj_c, idx_c, head_c, need_c;
    ppu_context* ctx = (ppu_context*)vctx;
    uint32_t obj, idx, base, row, head, need, floor;
    if (mode < 0) {
        const char* e = getenv("PS3_USLEEP_SYNCWAIT");
        mode = !e || !e[0] || e[0] == '1' ? 1 : e[0] == '2' ? 2 :
            e[0] == '3' && !e[1] ? 3 : e[0] == '4' && !e[1] ? 4 : e[0] == '5' && !e[1] ? 5 : 0;
    }
    if (!mode || (uint32_t)ctx->lr != (uint32_t)GT5P_SYNCWAIT_LR) return 0;
    if (!usec || usec >= 1000ull) return 0;
#ifdef _WIN32
    if (mode >= 4) {
        static volatile LONG owner;
        const LONG tid = (LONG)GetCurrentThreadId();
        LONG prior = InterlockedCompareExchange(&owner, tid, 0);
        if (prior && prior != tid) return 0;
    }
#endif
    obj = (uint32_t)ctx->gpr[30];
    idx = (uint32_t)ctx->gpr[31];
    if (obj < 0x10000u || idx > 7u)
        return ps3_syncwait_park(0, 0, 0, 0, usec);
    base = vm_read32(obj);
    if (base < 0x10000u || base >= 0xE0000000u)
        return ps3_syncwait_park(0, 0, 0, 0, usec);
    row = base + (idx << 4) + 0x40u;
    if (row < base || row >= 0xE0000000u - 16u)
        return ps3_syncwait_park(0, 0, 0, 0, usec);
    head = vm_read16(row);
    if (mode >= 3 || !have || obj_c != obj || idx_c != idx || head_c != head) {
        need_c = gt5p_sync_need(base, idx);
        obj_c = obj;
        idx_c = idx;
        head_c = head;
        have = 1;
    }
    if (mode == 2 || need_c == 0xFFFFFFFFu)
        return ps3_syncwait_park(0, 0, 0, 0, usec);
    need = need_c;
    floor = sync_floor(row);
#ifdef _WIN32
    if (mode >= 4 && usec == 100 && idx <= 1 && floor < need && need < 0xFFFFu)
        return wait_for_progress(obj, base, row, head, need, floor, mode == 5);
#endif
    /* Only coalesce the known 100 us poll with a stable outstanding
     * dependency. A bounded timeout returns to the guest predicate even
     * for unobserved stores, queue recycling or a changed command list. */
    if (mode == 3 && usec == 100 && floor < need && need < 0xFFFFu &&
        vm_read32(obj) == base && vm_read16(row) == head)
        return ps3_syncwait_dependency(row, 16, need, floor, usec);
    return ps3_syncwait_park(row, 16, need, floor, usec);
}

void gt5p_syncwait_install(void)
{
    if (!GT5P_SYNCWAIT_LR) return;
    ps3_usleep_hook = gt5p_usleep_hook;
    fprintf(stderr, "[syncwait] frame-buffer poll at lr=0x%08X parks until the SPU row finishes\n",
            (unsigned)GT5P_SYNCWAIT_LR);
}
