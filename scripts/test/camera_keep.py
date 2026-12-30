"""The turn between a picture and the removal of Photo Mode's camera (src/gt5p_camera_keep.cpp, issue 108), offline.

Compiles the real file with a made-up "game": a frame thread whose pictures use a camera for a few
milliseconds, and a thread that takes the camera away and puts a new one in its place. Without the guard
pictures must meet a dead camera (else the test proves nothing), with it never. A removal inside a picture
must go through, and a turn that is never given back must cost one wait, not one a picture.
Usage: python scripts/test/camera_keep.py   (PS3RECOMP_DIR: the runtime, for ppu_context.h)"""
import os, pathlib, shutil, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
RT = pathlib.Path(os.environ.get("PS3RECOMP_DIR") or ROOT / "scratch/runtime")
if not (RT / "runtime/ppu/ppu_context.h").is_file():
    RT = ROOT.parent / "ps3recomp-tourline5"
clang = shutil.which("clang-cl") or r"C:\Program Files\LLVM\bin\clang-cl.exe"

MAIN = r"""
#include "ppu_context.h"
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
extern "C" {
typedef struct { uint64_t addr; void (*func)(ppu_context*); const char* name; } func_entry;
extern PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*);
PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*);
int gt5p_camera_picture(void*); int gt5p_camera_drop(void*); int gt5p_camera_drop_delete(void*);
}
static volatile LONG alive[2] = { 1, 0 }, now, met, pictures, drops, tail; static volatile bool stop, nest, leave;
static void after(void*) { InterlockedIncrement(&tail); }
static void dropped(ppu_context* c);
static void picture(ppu_context* c) {
    if (gt5p_camera_picture(c)) return;
    const LONG cam = now; Sleep(3);
    if (!nest && !alive[cam]) InterlockedIncrement(&met);
    if (nest) dropped(c);
    InterlockedIncrement(&pictures);
    g_trampoline_fn = after;                 /* the rest of a lifted function comes back this way */
}
static void run(void (*f)(ppu_context*), ppu_context* c) {
    f(c); while (g_trampoline_fn) { void (*t)(void*) = g_trampoline_fn; g_trampoline_fn = nullptr; t(c); }
}
static void take(ppu_context* c, int (*hook)(void*)) {
    if (hook(c)) return;
    if (leave) ExitThread(0);
    const LONG old = now; alive[!old] = 1; now = !old; alive[old] = 0; InterlockedIncrement(&drops);
}
static void plain(ppu_context* c) { take(c, gt5p_camera_drop); }
static void dropped(ppu_context* c) { take(c, gt5p_camera_drop_delete); }
extern "C" extern const func_entry function_table[] = { { 0x100, picture, "" }, { 0x200, plain, "" }, { 0x300, dropped, "" } };
extern "C" extern const uint64_t function_table_count = 3;
static DWORD WINAPI frames(void*) { static ppu_context c; while (!stop) run(picture, &c); return 0; }
static DWORD WINAPI one(void*) { static ppu_context c; run(dropped, &c); return 0; }
int main() {
    static ppu_context c;
    HANDLE t = CreateThread(0, 0, frames, 0, 0, 0);
    for (int i = 0; i < 150; i++) { run(i & 1 ? plain : dropped, &c); Sleep(i % 7); }
    stop = true; WaitForSingleObject(t, INFINITE);
    printf("%ld %ld %ld %ld ", met, pictures, drops, tail);
    nest = true; ULONGLONG a = GetTickCount64(); run(picture, &c); nest = false;
    printf("%ld %llu ", drops, GetTickCount64() - a);
    leave = true; t = CreateThread(0, 0, one, 0, 0, 0); WaitForSingleObject(t, INFINITE); leave = false;
    a = GetTickCount64(); run(picture, &c); const ULONGLONG first = GetTickCount64() - a;
    a = GetTickCount64(); for (int i = 0; i < 10; i++) run(picture, &c);
    printf("%llu %llu\n", first, GetTickCount64() - a);
}
"""


def ok(cond, what):
    print(("  ok    " if cond else "  FAIL  ") + what)
    if not cond:
        sys.exit(1)


with tempfile.TemporaryDirectory() as d:
    d = pathlib.Path(d)
    (d / "main.cpp").write_text(MAIN)
    r = subprocess.run([clang, "/nologo", "/O2", "/EHsc", "/std:c++20", "-Wno-everything", "/I", str(RT / "runtime/ppu"), "/I", str(RT / "include"),
                        "/DGT5P_CAMERA_KEEP_ADDRS=0x100u,0x200u,0x300u", "main.cpp", str(ROOT / "src/gt5p_camera_keep.cpp"), "/Fe:t.exe"],
                       cwd=d, capture_output=True, text=True)
    if r.returncode:
        sys.exit(r.stdout + r.stderr)

    def go(mode):
        r = subprocess.run([str(d / "t.exe")], capture_output=True, text=True, timeout=60, env={**os.environ, "GT5P_CAMERA_KEEP": mode})
        return [int(x) for x in r.stdout.split()], r.stderr

    v, _ = go("0")
    ok(v[0] > 20 and v[2] == 150, f"off: {v[0]} of {v[1]} pictures met a dead camera")
    v, log = go("1")
    met, pictures, drops, tail, nested, nested_ms, first, rest = v
    ok(met == 0 and pictures > 50 and drops == 150, f"on: none of {pictures} pictures did, with {drops} cameras taken away")
    ok(tail == pictures, "the rest of a lifted function runs before the turn is given back")
    ok(nested == 151 and nested_ms < 200, "a camera taken away inside a picture does not wait for that picture")
    ok(900 <= first < 1500 and rest < 500, f"a turn never given back costs one wait ({first} ms), then none ({rest} ms for ten pictures)")
    ok(0 < log.count("[camera-keep]") <= 21, "the log stays short")
print("PASS")
