/* Windows can keep most of the CPU asleep while the game is slow.
 *
 * To save power Windows "parks" cores and gives them no work until the awake ones are full. gt5-recomp's
 * players (MIT; third_party_notices/gt5-recomp-LICENSE.txt) had 6 to 8 of 10 CPUs asleep at 8 to 47 FPS.
 * A thread that may only run on a sleeping core wakes it, so when the signs in gt5p_unpark_core.h hold for
 * two seconds, the busiest SPU lanes are tied to idle cores, one each. If that does not raise the frame
 * rate within three seconds they are let go. The lanes take the mask at their next job (cellSpurs.c,
 * g_spurs_lane_unpark), so nothing else about their placement changes.
 *
 *   GT5P_UNPARK=0     never tie; 1 (default); 2: only log, tie nothing
 * The log has "[parked]" lines, also one a minute (at most 10) when CPUs slept while the game was slow. */
#include "gt5p_unpark_core.h"
#include "pt5_wine.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>

extern "C" volatile unsigned long g_spurs_lane_tid[16][8];
extern "C" volatile unsigned long long g_spurs_lane_unpark[16][8];
extern "C" volatile DWORD_PTR g_spurs_lane_allowed_mask;
extern "C" volatile LONG g_gt5p_frames;              /* gt5p_present.cpp: the game's own frames */
extern "C" int gt5p_flip_interval(void);
extern "C" int gt5p_game_frame_interval(void);

namespace {
const int kMax = 64;
struct Lane { unsigned long tid; ULONGLONG t; double used; } s_lane[16][8];
struct Perf { LARGE_INTEGER idle, kernel, user, dpc, interrupt; ULONG count; };
typedef LONG (WINAPI *QueryFn)(int, void*, ULONG, ULONG*);
typedef BOOL (WINAPI *CpuSetFn)(PSYSTEM_CPU_SET_INFORMATION, ULONG, PULONG, HANDLE, ULONG);
QueryFn s_query; CpuSetFn s_sets;

ULONGLONG ft(const FILETIME& f) { return (ULONGLONG)f.dwHighDateTime << 32 | f.dwLowDateTime; }

/* The CPUs in mask, how busy each was since the last call, and which are parked. 0 at the first call. */
int look(UnparkCpu* c, DWORD_PTR mask)
{
    static std::vector<Perf> now, last; static bool have;
    static std::vector<unsigned char> buf;
    ULONG need = 0;
    if (now.empty()) {
        const DWORD ncpu = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
        const size_t cap = ncpu > (DWORD)kMax ? (size_t)ncpu : (size_t)kMax;
        now.resize(cap); last.resize(cap);
    }
    LONG st = s_query(8 /* SystemProcessorPerformanceInformation */, now.data(), (ULONG)(now.size() * sizeof(Perf)), &need);
    if (st != 0 && need > now.size() * sizeof(Perf)) {
        const size_t cap = (size_t)(need / sizeof(Perf)) + 1;
        now.resize(cap); last.resize(cap);
        st = s_query(8, now.data(), (ULONG)(now.size() * sizeof(Perf)), &need);
    }
    if (st != 0) return 0;
    const int seen = (int)(need / sizeof(Perf));
    const int nuse = seen < kMax ? seen : kMax;
    double busy[kMax] = {};
    for (int i = 0; i < nuse; i++) {
        const double all = (double)(now[i].kernel.QuadPart - last[i].kernel.QuadPart + now[i].user.QuadPart - last[i].user.QuadPart);
        busy[i] = all > 0 ? 100.0 - 100.0 * (double)(now[i].idle.QuadPart - last[i].idle.QuadPart) / all : 100.0;
    }
    memcpy(last.data(), now.data(), (size_t)seen * sizeof(Perf));
    const bool first = !have; have = true;
    if (first) return 0;
    ULONG len = (ULONG)buf.size();
    if (buf.empty()) { buf.resize(32768); len = (ULONG)buf.size(); }
    if (!s_sets((PSYSTEM_CPU_SET_INFORMATION)buf.data(), (ULONG)buf.size(), &len, GetCurrentProcess(), 0)) {
        if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || !len) return 0;
        buf.resize(len);
        if (!s_sets((PSYSTEM_CPU_SET_INFORMATION)buf.data(), (ULONG)buf.size(), &len, GetCurrentProcess(), 0)) return 0;
    }
    int n = 0;
    for (ULONG at = 0; at + 8 <= len && n < kMax;) {
        const SYSTEM_CPU_SET_INFORMATION* s = (const SYSTEM_CPU_SET_INFORMATION*)(buf.data() + at);
        if (!s->Size) break;
        at += s->Size;
        const int id = s->CpuSet.LogicalProcessorIndex;
        if (s->Type != CpuSetInformation || s->CpuSet.Group || id >= nuse || !(mask >> id & 1)) continue;
        c[n++] = UnparkCpu{id, s->CpuSet.CoreIndex, s->CpuSet.EfficiencyClass, busy[id], s->CpuSet.Parked != 0};
    }
    return n;
}

/* CPU time of the lanes since the last call, in % of a CPU. */
void lanes(double seconds, UnparkSecond* s)
{
    for (int w = 0; w < 16; w++)
        for (int i = 0; i < 8; i++) {
            Lane& l = s_lane[w][i];
            const unsigned long tid = g_spurs_lane_tid[w][i];
            l.used = 0;
            if (tid != l.tid) { l.tid = tid; l.t = 0; g_spurs_lane_unpark[w][i] = 0; }
            if (!tid) continue;
            HANDLE h = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, tid);
            if (!h) continue;
            FILETIME a, b, k, u;
            if (GetThreadTimes(h, &a, &b, &k, &u)) {
                const ULONGLONG t = ft(k) + ft(u);
                if (l.t) l.used = (double)(t - l.t) * 1e-5 / seconds;
                l.t = t;
            }
            CloseHandle(h);
            if (l.used > s->top) s->top = l.used;
        }
}

DWORD WINAPI watch(LPVOID arg)
{
    const bool only_log = arg != nullptr;
    LARGE_INTEGER f, t0, t1; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&t0);
    LONG frames0 = g_gt5p_frames; ULONGLONG proc0 = 0;
    UnparkState st = {};
    double sum_parked = 0, sum_fps = 0; int slow = 0, minutes = 0, lines = 0;
    for (;;) {
        Sleep(1000);
        QueryPerformanceCounter(&t1);
        const double sec = (double)(t1.QuadPart - t0.QuadPart) / (double)f.QuadPart; t0 = t1;
        const LONG frames = g_gt5p_frames;
        UnparkSecond s = {(double)(frames - frames0) / sec, 59.94 / (std::max)(gt5p_flip_interval(), gt5p_game_frame_interval()), 0, 0};
        frames0 = frames;
        DWORD_PTR pm = 0, sm = 0; GetProcessAffinityMask(GetCurrentProcess(), &pm, &sm);
        const DWORD_PTR mask = g_spurs_lane_allowed_mask ? g_spurs_lane_allowed_mask : pm;
        UnparkCpu c[kMax];
        const int n = look(c, mask);
        lanes(sec, &s);
        FILETIME a, b, k, u; ULONGLONG proc = proc0;
        if (GetProcessTimes(GetCurrentProcess(), &a, &b, &k, &u)) proc = ft(k) + ft(u);
        const double all = proc0 ? (double)(proc - proc0) * 1e-5 / sec : 0; proc0 = proc;
        if (!n || sec > 3.0 || all <= 0) continue;          /* the first second, or the PC slept */
        /* What the game does on these CPUs: no more than they were busy, no more than it did at all
         * (the guest's own threads and the walker may have CPUs of their own outside the mask). */
        double busy = 0; int idle = 0, parked = 0;
        for (int i = 0; i < n; i++) { busy += c[i].busy; idle += c[i].busy < 10.0; parked += c[i].parked && c[i].busy < 10.0; }
        s.game = busy < all ? busy : all;

        if (s.fps >= 1.0 && s.fps < 0.85 * s.beat) { sum_parked += parked; sum_fps += s.fps; slow++; }
        if (slow == 60) {
            if (sum_parked >= 60.0 && minutes++ < 10)
                fprintf(stderr, "[parked] 60 slow seconds with %.1f of %d CPUs asleep on average, at %.1f fps\n", sum_parked / 60, n, sum_fps / 60);
            sum_parked = sum_fps = 0; slow = 0;
        }
        const bool squeezed = unpark_squeezed(c, n, s), asleep = unpark_asleep(c, n, s);
        const int what = unpark_step(&st, squeezed || asleep, s.fps);
        if (what == UNPARK_NOTHING) continue;
        int tied = 0;
        if (what == UNPARK_TIE && !only_log) {
            bool used[16][8] = {};
            for (int k2 = 0;; k2++) {
                int bw = -1, bi = 0; double best = 2.0;
                for (int w = 0; w < 16; w++) for (int i = 0; i < 8; i++)
                    if (!used[w][i] && s_lane[w][i].used >= best) { best = s_lane[w][i].used; bw = w; bi = i; }
                const uint64_t m = bw < 0 ? 0 : unpark_place(c, n, k2);
                if (!m) break;
                used[bw][bi] = true; g_spurs_lane_unpark[bw][bi] = m; tied++;
            }
        } else if (what == UNPARK_FREE || what == UNPARK_GAVE_UP)
            memset((void*)g_spurs_lane_unpark, 0, sizeof g_spurs_lane_unpark);
        if (lines++ < 24)
            fprintf(stderr, "[parked] %s: %.1f fps, %d of %d CPUs idle, %d asleep, game %.0f%%, busiest lane %.0f%%%s\n",
                    what == UNPARK_TIE ? (squeezed ? "a few CPUs do all the work" : "work, but CPUs asleep")
                  : what == UNPARK_HELPED ? "3 s later, better" : what == UNPARK_FREE ? "lanes free again" : "3 s later, no better: lanes free again",
                    s.fps, idle, n, parked, s.game, s.top,
                    what != UNPARK_TIE ? "" : only_log ? " (GT5P_UNPARK=2: nothing changed)" : tied ? " -> lanes tied to idle cores (GT5P_UNPARK=0: never)" : " -> no idle core");
    }
}
} // namespace

void gt5p_unpark_start(void)
{
    const char* e = getenv("GT5P_UNPARK");
    if (pt5_wine_active() && !(e && *e)) {
        fprintf(stderr, "[parked] skipped under Wine (GT5P_UNPARK=1 to force)\n");
        return;
    }
    const int mode = e && *e ? atoi(e) : 1;
    if (!mode) return;
    s_query = (QueryFn)(void*)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQuerySystemInformation");
    s_sets = (CpuSetFn)(void*)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetSystemCpuSetInformation");
    if (!s_query || !s_sets) return;
    if (HANDLE h = CreateThread(nullptr, 0, watch, mode == 2 ? (LPVOID)1 : nullptr, 0, nullptr)) CloseHandle(h);
}
#else
void gt5p_unpark_start(void) {}
#endif
