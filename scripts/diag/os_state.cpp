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
//               A,tid,group,mask                (each game thread's affinity, every 20th sample)
// OS_STATE_AFFINITY=<hex>: pin the sampler to these CPUs (keep it off the CPUs being judged).
// OS_STATE_FENCE=<hex>: DIAGNOSTIC PERTURBATION. Every 20th sample, every game thread that is not a guest PPU thread
//   (host ids from the engine's thread table; needs PPU_TABLE_RVA) and may run on these CPUs is moved off them
//   (SetThreadAffinityMask, its mask without these CPUs). Rows F,tid,old,new record each move.
#include <set>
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
struct ARow { int64_t q; uint32_t tid; uint16_t group; uint64_t mask; };

static HANDLE g_p;
static std::set<uint32_t> g_guest;
static uint64_t ft(FILETIME t) { return ((uint64_t)t.dwHighDateTime << 32) | t.dwLowDateTime; }

static void names(FILE* f, uint64_t table) {
    std::vector<uint8_t> b(kPpuSize * kPpuMax);
    SIZE_T got = 0;
    if (!table || !ReadProcessMemory(g_p, (void*)table, b.data(), b.size(), &got) || got != b.size()) {
        if (f) fprintf(f, "#names unreadable\n");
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
        if (f) fprintf(f, "N,%u,%s,%d\n", tid, n, pr);
        g_guest.insert(tid);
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
    if (const char* am = getenv("OS_STATE_AFFINITY")) {
        DWORD_PTR m = (DWORD_PTR)strtoull(am, nullptr, 16);
        if (!SetThreadAffinityMask(GetCurrentThread(), m)) { fprintf(stderr, "bad OS_STATE_AFFINITY\n"); return 2; }
        fprintf(f, "#sampler_affinity %llX\n", (unsigned long long)m);
    }
    std::vector<ARow> ar; size_t nsamp = 0;
    const char* fe = getenv("OS_STATE_FENCE");
    const uint64_t fence = fe ? strtoull(fe, nullptr, 16) : 0;
    if (fence && !table) { fprintf(stderr, "OS_STATE_FENCE needs PPU_TABLE_RVA\n"); return 2; }
    if (fence) fprintf(f, "#fence %llX\n", (unsigned long long)fence);
    struct FRow { int64_t q; uint32_t tid; uint64_t from, to; };
    std::vector<FRow> fr_rows;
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
                if (ppid == pid && fence && nsamp % 20 == 0 && !g_guest.count((uint32_t)(uintptr_t)t[i].tid)) {
                    HANDLE th = OpenThread(THREAD_QUERY_LIMITED_INFORMATION | THREAD_SET_LIMITED_INFORMATION, FALSE, (DWORD)(uintptr_t)t[i].tid);
                    GROUP_AFFINITY ga{};
                    if (th && GetThreadGroupAffinity(th, &ga) && (ga.Mask & fence) && (ga.Mask & ~fence)) {
                        const uint64_t to = (uint64_t)ga.Mask & ~fence;
                        if (SetThreadAffinityMask(th, (DWORD_PTR)to)) fr_rows.push_back({q.QuadPart, (uint32_t)(uintptr_t)t[i].tid, (uint64_t)ga.Mask, to});
                    }
                    if (th) CloseHandle(th);
                }
                if (ppid == pid && nsamp % 20 == 0) {
                    HANDLE th = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, (DWORD)(uintptr_t)t[i].tid);
                    GROUP_AFFINITY ga{};
                    if (th && GetThreadGroupAffinity(th, &ga)) ar.push_back({q.QuadPart, (uint32_t)(uintptr_t)t[i].tid, ga.Group, (uint64_t)ga.Mask});
                    if (th) CloseHandle(th);
                }
                if (ppid == pid)
                    tr.push_back({q.QuadPart, (uint32_t)(uintptr_t)t[i].tid, t[i].state, t[i].reason, t[i].prio,
                                  (uint64_t)t[i].kernel.QuadPart + (uint64_t)t[i].user.QuadPart, t[i].ctxsw});
                else if (ppid && (t[i].state == 1 || t[i].state == 2 || t[i].state == 3 || t[i].state == 7))
                    orow.push_back({q.QuadPart, ppid, (uint32_t)(uintptr_t)t[i].tid, t[i].state, t[i].prio});
            }
            if (!p->next) break;
            off += p->next;
        }
        nsamp++;
        if (fence && nsamp % 20 == 0) names(nullptr, table);   // new guest threads
        Sleep(period);
    }
    names(f, table);
    size_t ti = 0, oi = 0, ai = 0, fi = 0;
    for (const SRow& s : sr) {
        fprintf(f, "S,%lld,%u,%llu\n", s.q, s.clock, s.self);
        for (; ti < tr.size() && tr[ti].q == s.q; ti++)
            fprintf(f, "T,%u,%u,%u,%d,%llu,%u\n", tr[ti].tid, tr[ti].state, tr[ti].reason, tr[ti].prio, tr[ti].cpu, tr[ti].ctxsw);
        for (; oi < orow.size() && orow[oi].q == s.q; oi++)
            fprintf(f, "O,%u,%u,%u,%d\n", orow[oi].pid, orow[oi].tid, orow[oi].state, orow[oi].prio);
        for (; ai < ar.size() && ar[ai].q == s.q; ai++)
            fprintf(f, "A,%u,%u,%llX\n", ar[ai].tid, ar[ai].group, (unsigned long long)ar[ai].mask);
        for (; fi < fr_rows.size() && fr_rows[fi].q == s.q; fi++)
            fprintf(f, "F,%u,%llX,%llX\n", fr_rows[fi].tid, (unsigned long long)fr_rows[fi].from, (unsigned long long)fr_rows[fi].to);
    }
    fclose(f);
    fprintf(stderr, "[os_state] %zu samples, %zu thread rows\n", sr.size(), tr.size());
    return 0;
}
