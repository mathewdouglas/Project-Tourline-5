/* Priority screen (diagnostic, default off, private builds only; not in CMakeLists).
 *
 * GT5P_PRIO_SCREEN=<guest thread name>:<normal|noop>:<phase 0|1>, with GT5P_PRIO_SCREEN_CLOCK=<hex EA of the
 * big-endian replay clock word> (required), GT5P_PRIO_SCREEN_ARM (milestone, default RaceStart) and
 * GT5P_PRIO_SCREEN_CLIPS (<start ms>,<len ms>,<count>, default 2000,3000,10).
 *
 * Nothing is read from guest memory before the arm milestone has been seen; the first clock reading after it
 * must be at most 2000 ms (the replay's onset) and the clock may never go back. From then on, at every clip
 * boundary of the validated clock, the one live guest thread of that exact name is set either to Windows
 * THREAD_PRIORITY_NORMAL ("normal" mode, active clips of its phase) or back to the runtime's own mapping of
 * its current guest priority (every other clip, and every clip in "noop" mode). The runtime applies that
 * choice inside its mapping (ppu_prio_override_*), so the guest's own sys_ppu_thread_set_priority calls keep
 * it. Each boundary logs the clip, replay clock, QPC, host tid, guest priority, the level asked for and
 * GetThreadPriority after it, the guest's priority calls so far and the process CPU time. After the last clip, or on any failure
 * (onset missed, clock back or out of range, no unique thread, level not taken), the mapping is restored and
 * the screen stops. No affinity, process class or other thread is touched. */
#include <windows.h>
#include <stdio.h>
#include "gt5p_prio_screen_core.h"
#include "vm.h"

extern "C" int pad_milestone_reached(const char* name);
extern "C" void ppu_prio_override_config(const char* name, int lvl);
extern "C" int ppu_prio_override_set(int on, unsigned long* host_tid, int* guest_prio, int* requested,
                                     int* effective, long* guest_calls);

namespace {
PsOpts g_o;

int64_t read_clock(void)
{
    if (!vm_base) return -1;
    uint32_t v;
    memcpy(&v, vm_base + g_o.clock_ea, 4);
    return (int64_t)_byteswap_ulong(v);
}

int apply(int on, const char* what, int clip, int64_t clock)
{
    unsigned long tid = 0; int gp = 0, req = 0, eff = 0; long calls = 0;
    int m = ppu_prio_override_set(on, &tid, &gp, &req, &eff, &calls);
    LARGE_INTEGER q; QueryPerformanceCounter(&q);
    FILETIME c0, e0, k0, u0;
    unsigned long long cpu100ns = 0;
    if (GetProcessTimes(GetCurrentProcess(), &c0, &e0, &k0, &u0))
        cpu100ns = (((unsigned long long)k0.dwHighDateTime << 32) | k0.dwLowDateTime) +
                   (((unsigned long long)u0.dwHighDateTime << 32) | u0.dwLowDateTime);
    fprintf(stderr, "[prio-screen] %s clip=%d replay_ms=%lld qpc=%lld mode=%s phase=%d active=%d matches=%d "
            "hosttid=%lu guest_prio=%d requested=%d effective=%d guest_calls=%ld proc_cpu_ms=%llu\n",
            what, clip, (long long)clock, (long long)q.QuadPart, g_o.active_mode ? "normal" : "noop", g_o.phase, on,
            m, tid, gp, req, eff, calls, cpu100ns / 10000);
    fflush(stderr);
    if (m != 1) return 0;
    return req == eff;
}

DWORD WINAPI screen_thread(void*)
{
    while (!pad_milestone_reached(g_o.arm)) Sleep(20);
    ppu_prio_override_config(g_o.name, THREAD_PRIORITY_NORMAL);
    PsState s; ps_init(&s);
    char why[160];
    for (;;) {
        int64_t c = read_clock();
        int r = ps_step(&g_o, &s, c, why, sizeof why);
        if (r == PS_SWITCH) {
            if (!apply(s.active, "clip", s.clip, c)) {
                apply(0, "abort-restore", s.clip, c);
                fprintf(stderr, "[prio-screen] stopped: thread not unique or level not taken\n");
                return 0;
            }
        } else if (r == PS_END) {
            apply(0, "end-restore", s.clip, c);
            return 0;
        } else if (r == PS_FAIL) {
            apply(0, "abort-restore", s.clip, c);
            fprintf(stderr, "[prio-screen] stopped: %s\n", why);
            return 0;
        }
        Sleep(1);
    }
}

struct Start {
    Start()
    {
        char err[160] = "";
        int k = ps_parse(getenv("GT5P_PRIO_SCREEN"), getenv("GT5P_PRIO_SCREEN_CLOCK"), getenv("GT5P_PRIO_SCREEN_ARM"),
                         getenv("GT5P_PRIO_SCREEN_CLIPS"), &g_o, err, sizeof err);
        if (k < 0) { fprintf(stderr, "[prio-screen] invalid, off: %s\n", err); return; }
        if (k == 0) return;
        fprintf(stderr, "[prio-screen] armed on '%s': thread '%s' mode %s phase %d clock %08X clips %u+%u x%u\n",
                g_o.arm, g_o.name, g_o.active_mode ? "normal" : "noop", g_o.phase, g_o.clock_ea, g_o.start, g_o.len,
                g_o.count);
        HANDLE h = CreateThread(NULL, 0, screen_thread, NULL, 0, NULL);
        if (h) CloseHandle(h);
    }
} g_start;
}
