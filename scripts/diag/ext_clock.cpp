// Read a running game's guest memory from outside: find its race clock, then record it with process CPU.
// No relink and no hook, so the measured engine is the shipped one. Guest words are big-endian.
//
//   clang-cl /O2 /EHsc scripts\diag\ext_clock.cpp /Fe:ext_clock.exe
//   ext_clock find PID BASE [lo-hi ...]       words that advance like milliseconds or 60 Hz steps (4 snapshots)
//   ext_clock rec PID BASE ADDR[,ADDR] OUT.csv SECONDS
//   ext_clock rec-quiet ...                 same reads, without timeBeginPeriod
// Optional final argument STOP_MS ends after the first watched clock reaches it.
//
// BASE is the host address the log prints ("VM initialised (base=...)"). rec writes every 50 ms:
// unix_ms,qpc,qpc_freq,process_cpu_100ns,process_cycles,word... with CPU and words read back to back.
#include <windows.h>
#include <timeapi.h>
#pragma comment(lib, "winmm.lib")
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

static HANDLE g_p;
static uint64_t g_base;
static double now() { LARGE_INTEGER a, f; QueryPerformanceCounter(&a); QueryPerformanceFrequency(&f); return (double)a.QuadPart / f.QuadPart; }
static uint32_t be(uint32_t v) { return _byteswap_ulong(v); }

struct Seg { uint32_t ea; std::vector<uint32_t> d[4]; std::vector<double> t; };

static int find(int argc, char** argv) {
    std::vector<std::pair<uint32_t, uint32_t>> r;
    for (int i = 4; i < argc; i++) { char* e; uint32_t lo = strtoul(argv[i], &e, 16); r.push_back({lo, (uint32_t)strtoul(e + 1, nullptr, 16)}); }
    if (r.empty()) r = {{0x01600000, 0x01A00000}, {0x40000000, 0x50000000}};
    std::vector<Seg> s;
    for (auto& x : r)
        for (uint64_t a = g_base + x.first; a < g_base + x.second;) {
            MEMORY_BASIC_INFORMATION m;
            if (!VirtualQueryEx(g_p, (void*)a, &m, sizeof m)) break;
            uint64_t e = (uint64_t)m.BaseAddress + m.RegionSize;
            if (e > g_base + x.second) e = g_base + x.second;
            if (m.State == MEM_COMMIT && !(m.Protect & (PAGE_NOACCESS | PAGE_GUARD)))
                for (uint64_t b = a; b < e; b += 1 << 20) { Seg g; g.ea = (uint32_t)(b - g_base); size_t n = (size_t)(e - b < (1 << 20) ? e - b : 1 << 20); for (auto& d : g.d) d.resize(n / 4); g.t.resize(4); s.push_back(std::move(g)); }
            a = e;
        }
    for (int k = 0; k < 4; k++) {
        for (auto& g : s) { SIZE_T got = 0; g.t[k] = now(); ReadProcessMemory(g_p, (void*)(g_base + g.ea), g.d[k].data(), g.d[k].size() * 4, &got); }
        if (k < 3) Sleep(1000);
    }
    int n = 0;
    for (auto& g : s)
        for (size_t i = 0; i < g.d[0].size(); i++) {
            uint32_t v[4]; for (int k = 0; k < 4; k++) v[k] = be(g.d[k][i]);
            if (v[0] < 60 || v[0] > 900000) continue;
            for (double rate : {1000.0, 60.0}) {
                bool ok = true;
                for (int k = 1; k < 4 && ok; k++) { double w = (g.t[k] - g.t[k - 1]) * rate, d = (double)v[k] - v[k - 1]; ok = d > w * 0.9 - 2 && d < w * 1.05 + 2; }
                if (ok && n++ < 200) printf("%08X rate %4.0f  %u %u %u %u\n", (unsigned)(g.ea + i * 4), rate, v[0], v[1], v[2], v[3]);
            }
        }
    printf("%d candidate(s) in %zu MiB\n", n, s.size());
    return 0;
}

static int rec(int argc, char** argv) {
    std::vector<uint32_t> ea;
    for (char* p = argv[4]; *p;) { char* e; ea.push_back(strtoul(p, &e, 16)); p = *e ? e + 1 : e; }
    FILE* f = fopen(argv[5], "w");
    if (!f) return 2;
    fprintf(f, "unix_ms,qpc,qpc_freq,cpu_100ns,cycles"); for (uint32_t a : ea) fprintf(f, ",%08X", a); fprintf(f, "\n");
    const bool change_period = strcmp(argv[1], "rec-quiet") != 0;
    const uint32_t stop_at = argc >= 8 ? strtoul(argv[7], nullptr, 10) : 0;
    if (change_period) timeBeginPeriod(1);
    double end = now() + atof(argv[6]);
    LARGE_INTEGER q, fr; QueryPerformanceFrequency(&fr);
    while (now() < end) {
        FILETIME n, c, x, k, u; ULONG64 cyc = 0; std::vector<uint32_t> w(ea.size());
        if (WaitForSingleObject(g_p, 0) == WAIT_OBJECT_0) break;
        for (size_t i = 0; i < ea.size(); i++) {
            uint32_t v = 0; SIZE_T got = 0;
            if (!ReadProcessMemory(g_p, (void*)(g_base + ea[i]), &v, 4, &got) || got != 4) {
                fprintf(stderr, "clock read failed: %lu\n", GetLastError());
                fclose(f); if (change_period) timeEndPeriod(1); return 3;
            }
            w[i] = be(v);
        }
        QueryPerformanceCounter(&q); GetSystemTimePreciseAsFileTime(&n);
        if (!GetProcessTimes(g_p, &c, &x, &k, &u) || !QueryProcessCycleTime(g_p, &cyc)) {
            fprintf(stderr, "process CPU read failed: %lu\n", GetLastError());
            fclose(f); if (change_period) timeEndPeriod(1); return 3;
        }
        auto v = [](FILETIME t) { return ((uint64_t)t.dwHighDateTime << 32) | t.dwLowDateTime; };
        fprintf(f, "%.3f,%lld,%lld,%llu,%llu", (v(n) - 116444736000000000ull) / 1e4, q.QuadPart, fr.QuadPart, v(k) + v(u), cyc);
        for (uint32_t x2 : w) fprintf(f, ",%u", x2);
        fprintf(f, "\n"); fflush(f);
        if (stop_at && w[0] >= stop_at) break;
        Sleep(50);
    }
    fclose(f);
    if (change_period) timeEndPeriod(1);
    return 0;
}

int main(int argc, char** argv) {
    if (argc < 4) { puts("ext_clock find|rec PID BASE ..."); return 2; }
    g_p = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | SYNCHRONIZE, FALSE, strtoul(argv[2], nullptr, 10));
    g_base = strtoull(argv[3], nullptr, 16);
    if (!g_p) { fprintf(stderr, "cannot open process: %lu\n", GetLastError()); return 2; }
    if (!strcmp(argv[1], "find")) return find(argc, argv);
    if ((!strcmp(argv[1], "rec") || !strcmp(argv[1], "rec-quiet")) && argc >= 7) {
        int result = rec(argc, argv); CloseHandle(g_p); return result;
    }
    return 2;
}
