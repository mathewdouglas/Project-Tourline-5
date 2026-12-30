"""The remembered environment (src/gt5p_getenv.cpp), offline: linked as the engines are (DLL runtime, clang, lld), eight threads
ask for 600 names, set and not set, through their own and through reused buffers, while another changes them. Every answer must
be one the name has had, the last one after the changes end, and the calls must really come to our function.
Usage: python scripts/test/getenv_fast.py"""
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
clang = shutil.which("clang-cl") or r"C:\Program Files\LLVM\bin\clang-cl.exe"
MAIN = r"""
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
volatile int g_ps3_ab = -1;
static char names[600][24]; static volatile LONG stop, wrong; static volatile size_t sink;
static DWORD WINAPI ask(void* p) {
    unsigned r = (unsigned)(size_t)p * 7919u + 1; char buf[24];
    while (!stop) for (int k = 0; k < 2000; k++) {
        r = r * 1664525u + 1013904223u; const int i = (r >> 8) % 600; const char* n = names[i];
        if (r & 1) { strcpy(buf, n); n = buf; }
        const char* v = getenv(n);                      /* 0..199 are never set, 200..399 always the same */
        if (i < 200 ? v != NULL : i < 400 ? !v || atoi(v) != i : 0) InterlockedIncrement(&wrong);
        sink += v != NULL;
    }
    return 0;
}
static double ns(void) { LARGE_INTEGER a, b, f; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&a);
    for (int i = 0; i < 100000; i++) sink += (size_t)getenv("PT5_NOT_THERE"); QueryPerformanceCounter(&b);
    return (double)(b.QuadPart - a.QuadPart) * 1e9 / (double)f.QuadPart / 100000; }
int main(void) {
    char t[64]; HANDLE h[8]; int bad = 0;
    for (int i = 0; i < 600; i++) { sprintf(names[i], "PT5_TEST_%d", i); if (i >= 200) { sprintf(t, "%d", i); _putenv_s(names[i], t); } }
    for (int i = 0; i < 8; i++) h[i] = CreateThread(0, 0, ask, (void*)(size_t)i, 0, 0);
    for (int n = 0; n < 66000; n++) {                   /* more changes than the number in an answer can hold */
        const int i = 400 + n % 200; sprintf(t, "%s=%d", names[i], n); if (n % 7 == 3) *strchr(t, '=') = '=', strcpy(strchr(t, '=') + 1, "");
        _putenv(t); const char* v = getenv(names[i]);
        if (n % 7 == 3 ? v != NULL : !v || atoi(v) != n) bad++;
    }
    stop = 1; WaitForMultipleObjects(8, h, 1, INFINITE);
    printf("RESULT wrong %ld late %d ns %.0f\n", wrong, bad, ns()); return 0;
}
"""


def main():
    vswhere = os.path.expandvars(r"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe")
    vs = subprocess.run([vswhere, "-latest", "-products", "*", "-property", "installationPath"], capture_output=True, text=True).stdout.strip()
    bat = pathlib.Path(vs) / "VC/Auxiliary/Build/vcvars64.bat"
    ok = True
    with tempfile.TemporaryDirectory() as d:
        d = pathlib.Path(d)
        (d / "m.c").write_text(MAIN)
        for lto in ("", "-flto=thin"):
            (d / "b.cmd").write_text(f'@call "{bat}" >nul\n@"{clang}" /nologo /O2 /MD {lto} -D_CRT_SECURE_NO_WARNINGS -w m.c "{ROOT / "src/gt5p_getenv.cpp"}" '
                                     f'/Fe:t.exe -fuse-ld=lld\n')
            r = subprocess.run(["cmd", "/c", str(d / "b.cmd")], cwd=d, capture_output=True, text=True)
            if r.returncode:
                sys.exit("FAIL: does not build\n" + r.stdout + r.stderr)
            took = {}
            for mode in ("1", "2", "0"):
                r = subprocess.run([str(d / "t.exe")], capture_output=True, text=True, timeout=300, env=dict(os.environ, GT5P_GETENV_FAST=mode))
                w = r.stdout.split()
                good = r.returncode == 0 and w[:5] == ["RESULT", "wrong", "0", "late", "0"] and "[getenv]" not in r.stderr
                took[mode] = float(w[6]) if len(w) > 6 else -1
                print(f"  {'ok  ' if good else 'FAIL'}  {lto or 'plain'}, GT5P_GETENV_FAST={mode}: {r.stdout.strip()} {r.stderr[:300]}")
                ok &= good
            if not took["1"] * 5 < took["0"]:
                ok = False
                print("  FAIL  the calls do not come to our function")
    print("PASS" if ok else "FAIL")
    return not ok


if __name__ == "__main__":
    sys.exit(main())
