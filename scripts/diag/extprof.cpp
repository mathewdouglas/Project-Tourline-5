// Whole-process CPU profile of a running game, taken from outside: no elevation, no relink, no hook.
//
//   clang-cl /O2 /EHsc /std:c++17 scripts\diag\extprof.cpp /Fe:extprof.exe
//   extprof PID OUT.txt SECONDS [PERIOD_US=2000] [THREADS]
//
// THREADS (part of a name, "spurs-lane"): for these threads every address into the program on the first 8 KB of
// the stack is kept as well, for extprof.py --under (which job was the support code working for).
//
// Each round looks at every thread. One that used CPU since the last look is suspended for a few microseconds;
// its instruction pointer gets the cycles it used (QueryThreadCycleTime), so sleeping threads cost nothing and
// weigh nothing. When the address is outside the program (a DLL or the kernel call stub), the first return
// address into the program on its stack is kept too. Read it with scripts/diag/extprof.py and the build's map.
//
// Output:  M,name,base,size   P,seconds,total_cycles,samples   T,tid,name,cycles
//          S,tid,rva,caller_rva,module,cycles,samples          (rva is module relative)
//          D,tid,rva,module,stack rva,stack rva...             (one line a sample, THREADS only)
#include <windows.h>
#include <tlhelp32.h>
#include <psapi.h>
#include <timeapi.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <tuple>
#include <vector>
#pragma comment(lib, "winmm.lib")
#pragma comment(lib, "psapi.lib")
struct Mod { std::string name; uint64_t base, size; };
struct Th { HANDLE h; uint64_t last, total; std::string name; };
static std::string narrow(const wchar_t* w) { char b[256] = {}; WideCharToMultiByte(CP_UTF8, 0, w, -1, b, 255, 0, 0); return b; }
int main(int c, char** v) {
    if (c < 4) { fprintf(stderr, "extprof PID OUT SECONDS [PERIOD_US]\n"); return 2; }
    DWORD pid = atoi(v[1]); double secs = atof(v[3]); int per = c > 4 ? atoi(v[4]) : 2000;
    HANDLE p = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, pid);
    if (!p) { fprintf(stderr, "OpenProcess %lu\n", GetLastError()); return 1; }
    std::vector<Mod> mods; HMODULE hm[512]; DWORD need = 0;
    if (EnumProcessModules(p, hm, sizeof hm, &need)) for (DWORD i = 0; i < need / sizeof(HMODULE) && i < 512; i++) {
        char n[MAX_PATH]; MODULEINFO mi; GetModuleBaseNameA(p, hm[i], n, MAX_PATH); GetModuleInformation(p, hm[i], &mi, sizeof mi);
        mods.push_back({n, (uint64_t)mi.lpBaseOfDll, mi.SizeOfImage});
    }
    if (mods.empty()) return 1;
    const uint64_t eb = mods[0].base, ee = eb + mods[0].size;
    const char* deep = c > 5 ? v[5] : nullptr; std::string dtext; static uint64_t big[1024];
    std::map<DWORD, Th> th; std::map<std::tuple<DWORD, uint64_t, uint64_t, int>, std::pair<uint64_t, uint32_t>> hist;
    timeBeginPeriod(1); SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    LARGE_INTEGER f, t0, now; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&t0);
    double next_scan = 0; uint64_t samples = 0, all = 0; HANDLE tm = CreateWaitableTimerExW(0, 0, 2 /*high resolution*/, TIMER_ALL_ACCESS);
    for (;;) {
        QueryPerformanceCounter(&now); double t = double(now.QuadPart - t0.QuadPart) / f.QuadPart; if (t >= secs) break;
        if (t >= next_scan) {
            next_scan = t + 2; HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0); THREADENTRY32 e{sizeof e};
            for (BOOL ok = Thread32First(s, &e); ok; ok = Thread32Next(s, &e)) if (e.th32OwnerProcessID == pid && !th.count(e.th32ThreadID)) {
                HANDLE h = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, e.th32ThreadID); if (!h) continue;
                Th x{h, 0, 0, ""}; ULONG64 cy = 0; QueryThreadCycleTime(h, &cy); x.last = cy; PWSTR d = 0;
                if (SUCCEEDED(GetThreadDescription(h, &d)) && d) { x.name = narrow(d); LocalFree(d); } th[e.th32ThreadID] = x;
            }
            CloseHandle(s);
        }
        for (auto& [tid, x] : th) {
            ULONG64 cy = 0; if (!QueryThreadCycleTime(x.h, &cy)) continue; uint64_t d = cy - x.last; if (d < 20000) continue; x.last = cy;
            if (SuspendThread(x.h) == (DWORD)-1) continue;
            alignas(16) CONTEXT k; k.ContextFlags = CONTEXT_CONTROL; uint64_t rip = 0, rsp = 0, st[96]; SIZE_T got = 0;
            if (GetThreadContext(x.h, &k)) { rip = k.Rip; rsp = k.Rsp; }
            if (rip && (rip < eb || rip >= ee)) ReadProcessMemory(p, (void*)rsp, st, sizeof st, &got);
            SIZE_T bgot = 0; const bool dp = deep && rip && x.name.find(deep) != std::string::npos;
            if (dp) for (SIZE_T w : {sizeof big, sizeof big / 4, sizeof big / 16}) if (ReadProcessMemory(p, (void*)rsp, big, w, &bgot) && bgot) break;
            ResumeThread(x.h);
            if (!rip) continue;
            uint64_t cal = 0; for (size_t i = 0; i < got / 8; i++) if (st[i] >= eb + 0x1000 && st[i] < ee) { cal = st[i] - eb; break; }
            int m = -1; for (size_t i = 0; i < mods.size(); i++) if (rip >= mods[i].base && rip < mods[i].base + mods[i].size) { m = (int)i; break; }
            auto& q = hist[{tid, m >= 0 ? rip - mods[m].base : rip, cal, m}]; q.first += d; q.second++; x.total += d; all += d; samples++;
            if (dp) {
                char b[64]; snprintf(b, sizeof b, "D,%lu,%llx,%s", tid, (unsigned long long)(m >= 0 ? rip - mods[m].base : rip), m >= 0 ? mods[m].name.c_str() : "?"); dtext += b;
                int kept = 0; for (size_t i = 0; i < bgot / 8 && kept < 24; i++) if (big[i] >= eb + 0x1000 && big[i] < ee) { snprintf(b, sizeof b, ",%llx", (unsigned long long)(big[i] - eb)); dtext += b; kept++; }
                dtext += '\n';
            }
        }
        LARGE_INTEGER w; w.QuadPart = -10LL * per; if (tm && SetWaitableTimer(tm, &w, 0, 0, 0, 0)) WaitForSingleObject(tm, 50); else Sleep(per / 1000 + 1);
    }
    FILE* o = fopen(v[2], "w"); if (!o) return 1;
    for (auto& m : mods) fprintf(o, "M,%s,%llx,%llx\n", m.name.c_str(), m.base, m.size);
    fprintf(o, "P,%.3f,%llu,%llu\n", secs, all, samples);
    for (auto& [tid, x] : th) if (x.total) fprintf(o, "T,%lu,%s,%llu\n", tid, x.name.c_str(), x.total);
    for (auto& [k, q] : hist) fprintf(o, "S,%lu,%llx,%llx,%s,%llu,%u\n", std::get<0>(k), std::get<1>(k), std::get<2>(k), std::get<3>(k) >= 0 ? mods[std::get<3>(k)].name.c_str() : "?", q.first, q.second);
    fwrite(dtext.data(), 1, dtext.size(), o); fclose(o); printf("%llu samples, %.1f Gcycles\n", samples, all / 1e9); return 0;
}
