// Windows' own scheduler state of every thread of a running game, sampled from outside, beside its race clock.
// No elevation, no relink, no hook: NtQuerySystemInformation(SystemProcessInformation) returns each thread's
// kernel state (running, ready, standby, deferred ready, waiting + reason), CPU time and context switches.
// It is a sample, not an event trace: an interval shorter than the period can be missed or misplaced.
//
//   clang-cl /O2 /EHsc scripts\diag\os_state.cpp /Fe:os_state.exe
//   os_state PID OUT.csv SECONDS PERIOD_MS [VMBASE CLOCK_EA] [PPU_TABLE_RVA]
//
// VMBASE is the host address of guest memory ("VM initialised (base=...)"), CLOCK_EA a guest word read each sample
// (big-endian). PPU_TABLE_RVA is g_ppu_threads' offset from gt5.exe's base (from the exact build's map): guest
// thread names and their host thread ids are read from it at the start and end (layout checked below).
// Output rows:  N,tid,guest_name,guest_prio       (name table)
//               S,qpc,clock,self_cpu_100ns      (sample header; self = this sampler's own CPU)
//               T,tid,state,wait_reason,prio,cpu_100ns,ctxsw   (each thread of the game, every sample)
//               O,pid,tid,state,prio            (threads of other processes that are running or ready)
// The sampler runs at THREAD_PRIORITY_HIGHEST: its own CPU is in the S rows so its cost can be judged.
#include <windows.h>
#include <psapi.h>
#include <timeapi.h>
#pragma comment(lib, "winmm.lib")
#pragma comment(lib, "ntdll.lib")
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

extern "C" LONG NTAPI NtQuerySystemInformation(ULONG, PVOID, ULONG, PULONG);

#pragma pack(push, 8)
struct Thr {  // SYSTEM_THREAD_INFORMATION, x64
    LARGE_INTEGER kernel, user, create; ULONG wait_time; PVOID start; HANDLE pid, tid;
    LONG prio, base_prio; ULONG ctxsw, state, reason;
};
struct Proc {  // SYSTEM_PROCESS_INFORMATION, x64, up to the thread array
    ULONG next, nthreads; uint8_t pad0[48]; uint16_t name_len, name_max; PWSTR name; LONG base_prio;
    HANDLE pid, ppid; uint8_t pad1[256 - 96];
};
#pragma pack(pop)
static_assert(sizeof(Thr) == 80, "SYSTEM_THREAD_INFORMATION");
static_assert(sizeof(Proc) == 256, "SYSTEM_PROCESS_INFORMATION");
static_assert(offsetof(Proc, pid) == 80, "UniqueProcessId");

// ppu_thread_info (runtime sys_ppu_thread.h, measured with the build's compiler): name at 1120, priority 1184,
// host_tid 1248, size 1264, state at 0; 64 slots.
constexpr size_t kPpuSize = 1264, kPpuName = 1120, kPpuPrio = 1184, kPpuTid = 1248, kPpuMax = 64;

struct TRow { int64_t q; uint32_t tid, state, reason; int32_t prio; uint64_t cpu; uint32_t ctxsw; };
struct ORow { int64_t q; uint32_t pid, tid, state; int32_t prio; };
struct SRow { int64_t q; uint32_t clock; uint64_t self; };

static HANDLE g_p;
static uint64_t ft(FILETIME t) { return ((uint64_t)t.dwHighDateTime << 32) | t.dwLowDateTime; }

static void names(FILE* f, uint64_t table) {
    std::vector<uint8_t> b(kPpuSize * kPpuMax);
    SIZE_T got = 0;
    if (!table || !ReadProcessMemory(g_p, (void*)table, b.data(), b.size(), &got) || got != b.size()) {
        fprintf(f, "#names unreadable\n");
        return;
    }
    for (size_t i = 0; i < kPpuMax; i++) {
        const uint8_t* e = &b[i * kPpuSize];
        int st; memcpy(&st, e, 4);
        if (!st) continue;
        char n[65]; memcpy(n, e + kPpuName, 64); n[64] = 0;
        for (char* c = n; *c; c++) if (*c == ',' || *c < 32) *c = '_';
        int32_t pr; memcpy(&pr, e + kPpuPrio, 4);
        uint32_t tid; memcpy(&tid, e + kPpuTid, 4);
        fprintf(f, "N,%u,%s,%d\n", tid, n, pr);
    }
}

int main(int argc, char** argv) {
    if (argc < 5) { puts("os_state PID OUT.csv SECONDS PERIOD_MS [VMBASE CLOCK_EA] [PPU_TABLE_RVA]"); return 2; }
    const DWORD pid = strtoul(argv[1], nullptr, 10);
    g_p = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | SYNCHRONIZE, FALSE, pid);
    if (!g_p) { fprintf(stderr, "cannot open process: %lu\n", GetLastError()); return 2; }
    const double secs = atof(argv[3]);
    const DWORD period = strtoul(argv[4], nullptr, 10);
    const uint64_t vmbase = argc > 6 ? strtoull(argv[5], nullptr, 16) : 0, clock_ea = argc > 6 ? strtoull(argv[6], nullptr, 16) : 0;
    uint64_t table = 0;
    if (argc > 7) {
        HMODULE m; DWORD need;
        if (EnumProcessModules(g_p, &m, sizeof m, &need)) table = (uint64_t)m + strtoull(argv[7], nullptr, 16);
    }
    FILE* f = fopen(argv[2], "w");
    if (!f) return 2;
    LARGE_INTEGER fr; QueryPerformanceFrequency(&fr);
    fprintf(f, "#os_state pid %lu period_ms %lu qpc_freq %lld cpus %lu\n", pid, period, fr.QuadPart, GetActiveProcessorCount(ALL_PROCESSOR_GROUPS));
    names(f, table);
    timeBeginPeriod(1);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    std::vector<uint8_t> buf(8 << 20);
    std::vector<TRow> tr; std::vector<ORow> orow; std::vector<SRow> sr;
    tr.reserve(4 << 20); sr.reserve(1 << 16);
    LARGE_INTEGER q0, q; QueryPerformanceCounter(&q0);
    const int64_t end = q0.QuadPart + (int64_t)(secs * fr.QuadPart);
    for (;;) {
        QueryPerformanceCounter(&q);
        if (q.QuadPart >= end || WaitForSingleObject(g_p, 0) == WAIT_OBJECT_0) break;
        ULONG len = 0;
        if (NtQuerySystemInformation(5, buf.data(), (ULONG)buf.size(), &len) < 0) { buf.resize(buf.size() * 2); continue; }
        uint32_t clock = 0;
        if (clock_ea) { uint32_t v = 0; SIZE_T got; ReadProcessMemory(g_p, (void*)(vmbase + clock_ea), &v, 4, &got); clock = _byteswap_ulong(v); }
        FILETIME a, b, k, u; GetThreadTimes(GetCurrentThread(), &a, &b, &k, &u);
        sr.push_back({q.QuadPart, clock, ft(k) + ft(u)});
        for (size_t off = 0;;) {
            const Proc* p = (const Proc*)&buf[off];
            const Thr* t = (const Thr*)(p + 1);
            const uint32_t ppid = (uint32_t)(uintptr_t)p->pid;
            for (ULONG i = 0; i < p->nthreads; i++) {
                if (ppid == pid)
                    tr.push_back({q.QuadPart, (uint32_t)(uintptr_t)t[i].tid, t[i].state, t[i].reason, t[i].prio,
                                  (uint64_t)t[i].kernel.QuadPart + (uint64_t)t[i].user.QuadPart, t[i].ctxsw});
                else if (ppid && (t[i].state == 1 || t[i].state == 2 || t[i].state == 3 || t[i].state == 7))
                    orow.push_back({q.QuadPart, ppid, (uint32_t)(uintptr_t)t[i].tid, t[i].state, t[i].prio});
            }
            if (!p->next) break;
            off += p->next;
        }
        Sleep(period);
    }
    names(f, table);
    size_t ti = 0, oi = 0;
    for (const SRow& s : sr) {
        fprintf(f, "S,%lld,%u,%llu\n", s.q, s.clock, s.self);
        for (; ti < tr.size() && tr[ti].q == s.q; ti++)
            fprintf(f, "T,%u,%u,%u,%d,%llu,%u\n", tr[ti].tid, tr[ti].state, tr[ti].reason, tr[ti].prio, tr[ti].cpu, tr[ti].ctxsw);
        for (; oi < orow.size() && orow[oi].q == s.q; oi++)
            fprintf(f, "O,%u,%u,%u,%d\n", orow[oi].pid, orow[oi].tid, orow[oi].state, orow[oi].prio);
    }
    fclose(f);
    fprintf(stderr, "[os_state] %zu samples, %zu thread rows\n", sr.size(), tr.size());
    return 0;
}
