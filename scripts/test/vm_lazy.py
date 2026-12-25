"""Guest memory taken from the PC when it is first touched (runtime/memory/vm_pages.h, PS3_VM_LAZY), and the watch on
what Windows can still hand out (libs/video/rsx_mem_watch.h, PS3_MEM_WATCH).

    python scripts/test/vm_lazy.py [--runtime DIR]

Real pages: touches by many threads, the write watch, files, and a process that is not allowed any more memory.
"""
import argparse, os, pathlib, shutil, subprocess, sys, tempfile

REPO = pathlib.Path(__file__).resolve().parents[2]
HARNESS = r"""
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include "runtime/memory/vm.h"
uint8_t* vm_base; uint32_t ppu_vm_size;
static void ps3_name_thread(const wchar_t* n) { (void)n; }
static int race; static volatile long cleared;
#include "libs/video/rsx_mem_watch.h"
static int rsx_race_scope_now(void) { return race; }
static void pso_warm_clear(void) { InterlockedIncrement(&cleared); }
static int bad;
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); bad++; } } while (0)
static volatile long faults;
static LONG CALLBACK handler(EXCEPTION_POINTERS* ep)
{
    const EXCEPTION_RECORD* er = ep->ExceptionRecord;
    if (er->ExceptionCode != EXCEPTION_ACCESS_VIOLATION || !vm_base) return EXCEPTION_CONTINUE_SEARCH;
    const uintptr_t at = er->ExceptionInformation[1];
    if (at < (uintptr_t)vm_base || at >= (uintptr_t)vm_base + 0x100000000ull) return EXCEPTION_CONTINUE_SEARCH;
    InterlockedIncrement(&faults);
    return vm_page_make(vm_base, (uint32_t)((at - (uintptr_t)vm_base) >> 16)) ? EXCEPTION_CONTINUE_EXECUTION : EXCEPTION_CONTINUE_SEARCH;
}
/* Every thread adds 1 to every 4 KB page: a page committed twice, or cleared by the second commit, loses counts. */
#define AREA 0x40000000u
#define PAGES 16384u
static volatile long go;
static DWORD WINAPI adder(LPVOID a) { (void)a; while (!go) { } for (uint32_t p = 0; p < PAGES; p++) InterlockedIncrement((volatile long*)(vm_base + AREA + p * 4096u + 8u)); return 0; }
static size_t in_use(void) { PROCESS_MEMORY_COUNTERS_EX c; c.cb = sizeof c; K32GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*)&c, sizeof c); return c.PrivateUsage >> 20; }
int main(int argc, char** argv)
{
    const char* mode = argc > 1 ? argv[1] : "lazy";
    AddVectoredExceptionHandler(1, handler);
    const size_t before = in_use();
    g_vm_lazy_on = 1;
    CHECK(vm_init() == CELL_OK);
    if (!strcmp(mode, "eager")) {               /* PS3_VM_LAZY=0: everything at once, nothing left to the handler */
        CHECK(!g_vm_lazy_on);
        CHECK(vm_commit_lazy(AREA, 1u << 20) == CELL_OK);
        CHECK(vm_page_there(0x0100) && vm_page_there(0x4000) && in_use() - before > 500);
        vm_base[AREA] = 1; CHECK(!faults);
        printf(bad ? "%d checks failed\n" : "eager: ok\n", bad); return bad != 0;
    }
    if (!strcmp(mode, "watch")) {               /* PS3_MEM_WATCH_TEST=300 is level 2: what was made ahead goes, once */
        memw_start(); Sleep(500); CHECK(g_rsx_mem_level == 2 && cleared == 1 && rsx_mem_low() && g_vm_no_memory);
        printf(bad ? "%d checks failed\n" : "watch: ok\n", bad); return bad != 0;
    }
    CHECK(g_vm_lazy_on && in_use() - before < 40);                                   /* main memory and stacks: nothing yet */
    CHECK(!vm_page_there(0x0100) && vm_page_lazy(0x0100) && vm_page_lazy(0x0FFF) && vm_page_lazy(0x1000) && !vm_page_lazy(0x1001) && !vm_page_lazy(0));
    CHECK(vm_base[0x01234567] == 0);                                                 /* a read commits its megabyte, no more */
    CHECK(faults == 1 && vm_page_there(0x0120) && vm_page_there(0x012F) && !vm_page_there(0x0130) && !vm_page_there(0x011F));
    vm_base[0x01200000] = 7; CHECK(faults == 1);
    vm_base[0x00010000] = 7; CHECK(faults == 2 && !vm_page_there(0) && vm_page_there(1) && vm_page_there(15) && !vm_page_there(16));   /* clipped to the area */
    vm_base[0xB0001234] = 3; CHECK(faults == 3 && vm_page_there(0xB000) && !vm_page_there(0xB001));   /* nobody's page: 64 KB, as before */
    CHECK(vm_commit(0x50020000u, 0x10000u) == CELL_OK); vm_commit_lazy(0x50000000u, 0x100000u);
    { DWORD old; VirtualProtect(vm_base + 0x50020000u, 0x10000, PAGE_READONLY, &old);
      vm_base[0x50000000u] = 1; CHECK(vm_page_there(0x5001) && !vm_page_there(0x5003));                /* what is there is left alone */
      MEMORY_BASIC_INFORMATION m; VirtualQuery(vm_base + 0x50020000u, &m, sizeof m); CHECK(m.Protect == PAGE_READONLY);
      vm_base[0x50050000u] = 1; CHECK(vm_page_there(0x5003) && vm_page_there(0x500F)); }
    /* the write watch over pages that are not there yet */
    { void* got[600]; ULONG_PTR n = 600; ULONG gran = 0;
      vm_commit_lazy(0x60000000u, 2u << 20);
      CHECK(GetWriteWatch(WRITE_WATCH_FLAG_RESET, vm_base + 0x60000000u, 2u << 20, got, &n, &gran) == 0 && n == 0);
      vm_base[0x60003000u] = 1; n = 600;
      CHECK(GetWriteWatch(WRITE_WATCH_FLAG_RESET, vm_base + 0x60000000u, 2u << 20, got, &n, &gran) == 0 && n == 1 && got[0] == vm_base + 0x60003000u); }
    /* threads together */
    { HANDLE t[8]; const long f0 = faults; const size_t u0 = in_use(); vm_commit_lazy(AREA, PAGES * 4096u);
      CHECK(in_use() - u0 < 8);
      for (int i = 0; i < 8; i++) t[i] = CreateThread(NULL, 0, adder, NULL, 0, NULL);
      go = 1; WaitForMultipleObjects(8, t, TRUE, INFINITE);
      int wrong = 0; for (uint32_t p = 0; p < PAGES; p++) wrong += *(long*)(vm_base + AREA + p * 4096u + 8u) != 8;
      CHECK(!wrong); CHECK(vm_pages_count(AREA >> 16, PAGES >> 4) == PAGES >> 4);
      printf("8 threads, 64 MB: %ld first touches\n", faults - f0); }
    /* Windows writes a file into memory that is not there: fails, and works once the pages are ready */
    { char name[MAX_PATH], dir[MAX_PATH]; GetTempPathA(MAX_PATH, dir); GetTempFileNameA(dir, "vml", 0, name);
      HANDLE f = CreateFileA(name, GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_FLAG_DELETE_ON_CLOSE, NULL);
      static char buf[300000]; memset(buf, 0x5A, sizeof buf); DWORD n = 0; WriteFile(f, buf, sizeof buf, &n, NULL);
      vm_commit_lazy(0x70000000u, 4u << 20); SetFilePointer(f, 0, NULL, FILE_BEGIN);
      CHECK(!ReadFile(f, vm_base + 0x7000FFF0u, sizeof buf, &n, NULL));
      vm_pages_ready(vm_base, 0x7000FFF0u, sizeof buf); SetFilePointer(f, 0, NULL, FILE_BEGIN);
      CHECK(ReadFile(f, vm_base + 0x7000FFF0u, sizeof buf, &n, NULL) && n == sizeof buf && !memcmp(buf, vm_base + 0x7000FFF0u, n));
      vm_pages_ready(vm_base, 0xFFFFFFF0u, 16); vm_pages_ready(vm_base, 0, 0);
      CloseHandle(f); }
    /* the levels, with their way back */
    CHECK(memw_level_of(5000, 0) == 0 && memw_level_of(767, 0) == 1 && memw_level_of(900, 1) == 1 && memw_level_of(1152, 1) == 0);
    CHECK(memw_level_of(383, 0) == 2 && memw_level_of(500, 2) == 2 && memw_level_of(576, 2) == 1 && memw_level_of(500, 1) == 1 && memw_level_of(1200, 2) == 0);
    /* no memory left: this process may have 40 MB more than now, the reserve is 192 MB */
    { s_memw_reserve = VirtualAlloc(NULL, MEMW_RESERVE, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE); g_vm_no_memory = memw_refused;
      HANDLE job = CreateJobObjectA(NULL, NULL); JOBOBJECT_EXTENDED_LIMIT_INFORMATION li; memset(&li, 0, sizeof li);
      li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_PROCESS_MEMORY; li.ProcessMemoryLimit = (in_use() + 40) << 20;
      CHECK(SetInformationJobObject(job, JobObjectExtendedLimitInformation, &li, sizeof li) && AssignProcessToJobObject(job, GetCurrentProcess()));
      vm_commit_lazy(0x80000000u, 400u << 20);
      for (uint32_t m = 0; m < 150; m++) vm_base[0x80000000u + (m << 20)] = (uint8_t)m;      /* past 40 MB only with the reserve */
      CHECK(!s_memw_reserve && s_memw_failed >= 1);
      const ULONGLONG t0 = GetTickCount64(); uint32_t m = 150;
      while (m < 400 && vm_page_make(vm_base, 0x8000u + (m << 4))) m++;
      CHECK(m > 150 && m < 400 && !vm_page_there(0x8000u + (m << 4)) && GetTickCount64() - t0 > 1000);   /* asked patiently, then said no */
      for (uint32_t k = 0; k < 150; k++) if (vm_base[0x80000000u + (k << 20)] != (uint8_t)k) { CHECK(!"data"); break; } }
    printf(bad ? "%d checks failed\n" : "lazy: ok\n", bad);
    return bad != 0;
}
"""

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--runtime", default=os.environ.get("PS3RECOMP_DIR", str(REPO.parent / "ps3recomp-tourline5")))
    a = ap.parse_args()
    cc = shutil.which("clang") or r"C:\Program Files\LLVM\bin\clang.exe"
    with tempfile.TemporaryDirectory() as d:
        c, x = pathlib.Path(d) / "t.c", pathlib.Path(d) / "t.exe"
        c.write_text(HARNESS)
        subprocess.run([cc, "-O2", "-Wall", "-Wno-unused-function", "-D_CRT_SECURE_NO_WARNINGS", "-I", a.runtime, "-I", str(pathlib.Path(a.runtime) / "include"),
                        str(c), "-o", str(x), "-lws2_32"], check=True)
        env = {k: v for k, v in os.environ.items() if not k.startswith(("PS3_", "RSX_"))}
        runs = [subprocess.Popen([str(x), m], env=env | e) for m, e in
                (("lazy", {}), ("watch", {"PS3_MEM_WATCH_TEST": "300"}), ("eager", {"PS3_VM_LAZY": "0"}))]
        rc = max([r.wait() != 0 for r in runs])
    return rc

sys.exit(main())
