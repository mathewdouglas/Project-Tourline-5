"""Two threads that list controllers through DirectInput at once can damage the heap.

    python scripts/test/dinput_race.py [--seconds 20] [--unlocked]

The game's wheel search and SDL both do it (2026-12-30: a crash 2 s after the start, in
dinput8.dll under SDL_Init). The test runs the runtime's own lock (ps3_dinput_lock.h) around
both: many short processes, each starting both at nearly the same moment as the game does, then
checking its heap; and wants no crash. --unlocked runs them as before 0.8.11, to see whether
this PC shows the fault. Prints how long one search takes.
"""
import argparse
import concurrent.futures
import pathlib
import random
import subprocess
import sys
import tempfile
import time

ROOT = pathlib.Path(__file__).resolve().parents[2]
SRC = r"""
#define DIRECTINPUT_VERSION 0x0800
#define CINTERFACE
#define COBJMACROS
#include <windows.h>
#include <dinput.h>
#include <stdio.h>
#include <stdlib.h>
#include "ps3_dinput_lock.h"
static int locked; static volatile LONG sdl_up, after; static volatile LONG scans; static LONG64 longest;
static BOOL CALLBACK cb(LPCDIDEVICEINSTANCEW d, LPVOID p) { (void)d; ++*(int*)p; return DIENUM_CONTINUE; }
static DWORD WINAPI wheel(LPVOID u) {
    IDirectInput8W* di = NULL; (void)u;
    if (locked) ps3_dinput_enter();
    if (FAILED(DirectInput8Create(GetModuleHandleW(NULL), DIRECTINPUT_VERSION, &IID_IDirectInput8W, (void**)&di, NULL))) exit(3);
    if (locked) ps3_dinput_leave();
    do {
        int n = 0; LARGE_INTEGER a, b, f;
        if (locked) ps3_dinput_enter();
        after = sdl_up;
        QueryPerformanceCounter(&a);
        IDirectInput8_EnumDevices(di, DI8DEVCLASS_GAMECTRL, cb, &n, DIEDFL_ATTACHEDONLY);
        QueryPerformanceCounter(&b); QueryPerformanceFrequency(&f);
        if (locked) ps3_dinput_leave();
        { LONG64 us = (b.QuadPart - a.QuadPart) * 1000000 / f.QuadPart; if (us > longest) longest = us; }
        InterlockedIncrement(&scans);
    } while (0);
    return 0;
}
int main(int argc, char** argv) {
    HMODULE m = LoadLibraryA(argv[1]); if (!m) return 4;
    int (*init)(unsigned) = (int(*)(unsigned))GetProcAddress(m, "SDL_Init");
    void (*quit)(void) = (void(*)(void))GetProcAddress(m, "SDL_Quit");
    void (*ready)(void) = (void(*)(void))GetProcAddress(m, "SDL_SetMainReady");
    int (*hint)(const char*, const char*) = (int(*)(const char*, const char*))GetProcAddress(m, "SDL_SetHint");
    const int offset = atoi(argv[2]);     /* ms: SDL after the wheel search, or before it */
    locked = atoi(argv[3]); (void)argc;
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    ready(); hint("SDL_JOYSTICK_THREAD", "1");
    HANDLE t = NULL;
    if (offset >= 0) { t = CreateThread(NULL, 0, wheel, NULL, 0, NULL); Sleep(offset); }
    else { t = CreateThread(NULL, 0, wheel, NULL, CREATE_SUSPENDED, NULL); }
    if (offset < 0) ResumeThread(t);
    if (locked) ps3_dinput_enter();
    const int r = init(0x2000);
    if (locked) ps3_dinput_leave();
    InterlockedExchange(&sdl_up, 1);
    if (r) return 5;
    while (WaitForSingleObject(t, 1) == WAIT_TIMEOUT) { MSG m; PeekMessageW(&m, NULL, 0, 0, PM_NOREMOVE | PM_QS_SENDMESSAGE); }
    if (!HeapValidate(GetProcessHeap(), 0, NULL)) return 6;
    printf("%lld %ld\n", longest, after);
    fflush(stdout); TerminateProcess(GetCurrentProcess(), 0);
    return 0;
}
"""


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--seconds", type=int, default=20)
    ap.add_argument("--processes", type=int, default=6)
    ap.add_argument("--unlocked", action="store_true")
    a = ap.parse_args()
    import os
    rt = pathlib.Path(os.environ.get("PS3RECOMP_DIR", ROOT / "scratch/runtime"))
    sdl = next(p for p in (ROOT / "build/SDL2.dll", *ROOT.glob("third_party/**/x64/SDL2.dll"), *ROOT.glob("scratch/**/x64/SDL2.dll")) if p.exists())
    vs = subprocess.check_output([r"C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe", "-latest", "-property", "installationPath"], text=True).strip()
    with tempfile.TemporaryDirectory() as td:
        td = pathlib.Path(td)
        (td / "t.c").write_text(SRC)
        (td / "b.bat").write_text(f'@call "{vs}\\VC\\Auxiliary\\Build\\vcvars64.bat" >nul 2>nul\n@set "PATH=C:\\Program Files\\LLVM\\bin;%PATH%"\n'
                                  f'@clang-cl /nologo /O2 -D_CRT_SECURE_NO_WARNINGS -I"{rt / "libs/hardware"}" "{td / "t.c"}" /Fo"{td}\\\\" /Fe:"{td / "t.exe"}" dinput8.lib dxguid.lib user32.lib\n')
        subprocess.run(["cmd", "/c", str(td / "b.bat")], check=True, stdout=subprocess.DEVNULL)
        end, bad, runs, us, codes = time.monotonic() + a.seconds, 0, 0, [], {}
        rnd = random.Random(1)

        def one(_):
            r = []
            while time.monotonic() < end:
                p = subprocess.run([str(td / "t.exe"), str(sdl), str(rnd.randint(-1, 250)), "0" if a.unlocked else "1"], capture_output=True, text=True)
                r.append((p.returncode & 0xFFFFFFFF, p.stdout.strip()))
            return r
        with concurrent.futures.ThreadPoolExecutor(a.processes) as pool:
            for code, out in sum(pool.map(one, range(a.processes)), []):
                runs += 1
                bad += code != 0
                codes[f"0x{code:08X}"] = codes.get(f"0x{code:08X}", 0) + 1
                if code == 0:
                    us.append((int(out.split()[0]), int(out.split()[1])))
    print(f"{runs} starts, exit codes {codes}")
    longest = {}
    for up, what in ((0, "before SDL is up"), (1, "after")):
        v = sorted(t for t, a_ in us if a_ == up) or [0]
        longest[up] = v[-1]
        print(f"  a search {what}: {len(v)}, median {v[len(v) // 2] / 1000:.0f} ms, longest {v[-1] / 1000:.0f} ms, over 1 s: {sum(t > 1000000 for t in v)}")
    print("without the lock:" if a.unlocked else "with the lock:", f"{bad} of {runs} crashed", "" if a.unlocked else "PASS" if not bad and longest[0] < 4000000 else "FAILED")
    return 0 if a.unlocked else bad != 0 or longest[0] >= 4000000


if __name__ == "__main__":
    sys.exit(main())
