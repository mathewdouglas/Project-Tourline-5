"""Test the reflection cube face schedule (src/gt5p_reflect.cpp) without the game.

    .venv\\Scripts\\python scripts\\test\\reflect_faces.py

Compiles the module against a stand-in guest and drives it as the six-face loop does. Also checks
that each target's hook address is listed in config/targets.json. Needs PS3RECOMP_DIR or
scratch/runtime for ppu_context.h.
"""
import json
import os
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
RUNTIME = Path(os.environ.get("PS3RECOMP_DIR", ROOT / "scratch/runtime"))

HARNESS = r'''
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "ppu_context.h"
#include "gt5p_reflect.h"
static uint8_t mem[0x10000];
extern "C" { uint8_t* vm_base = mem; static uint32_t fr; uint32_t cellGcm_flip_request_count(void) { return fr; }
             int gt5p_reflect_face(void*); }
static int bad;
#define CHECK(c, what) do { bool ok_ = (c); printf("%s %s\n", ok_ ? "PASS" : "FAIL", what); if (!ok_) bad++; } while (0)
/* one pass of the title's loop: bit = face drawn */
static unsigned pass(uint32_t cube, uint32_t owner) {
    static ppu_context ctx; unsigned m = 0;
    for (int f = 0; f < 6; f++) {
        ctx.gpr[3] = owner; ctx.gpr[5] = cube; ctx.gpr[7] = f;
        if (!gt5p_reflect_face(&ctx)) m |= 1u << f;
    }
    return m;
}
int main() {
    bool all = true;
    for (int i = 0; i < 40; i++) { fr++; all &= pass(0x100, 0x200) == 0x3F; }
    CHECK(all, "default draws every face");

    for (int n = 1; n <= 5; n++) {
        gt5p_reflect_set_faces(n);
        fr += 5;
        bool warm = true, count = true; int last[6]; int worst = 0;
        for (int i = 0; i < 8; i++) { fr++; warm &= pass(0x100, 0x200) == 0x3F; }
        for (int& l : last) l = 0;
        for (int i = 1; i <= 60; i++) {
            fr++;
            unsigned m = pass(0x100, 0x200); int c = 0;
            for (int f = 0; f < 6; f++) if (m >> f & 1) { c++; if (i - last[f] > worst) worst = i - last[f]; last[f] = i; }
            count &= c == n;
        }
        char t[96]; const int cycle = (6 + n - 1) / n;
        snprintf(t, sizeof t, "%d a frame: full while warming up", n); CHECK(warm, t);
        snprintf(t, sizeof t, "%d a frame: exactly %d faces, none older than %d frames (%d)", n, n, cycle, worst);
        CHECK(count && worst <= cycle, t);
    }
    gt5p_reflect_set_faces(3);
    fr += 1; CHECK(pass(0x100, 0x200) != 0x3F, "running cube is split");
    fr += 4; CHECK(pass(0x100, 0x200) == 0x3F, "a missed frame redraws everything");
    for (int i = 0; i < 20; i++) { fr++; pass(0x100, 0x200); }
    fr++; CHECK(pass(0x100, 0x300) == 0x3F, "another renderer redraws everything");
    all = true;
    for (int i = 0; i < 30; i++) { fr++; all &= pass(0x100, 0x200) == 0x3F; all &= pass(0x100, 0x200) == 0x3F; }
    CHECK(all, "a cube drawn twice in a frame is never split");
    all = true;
    for (int i = 0; i < 30; i++) { fr++; pass(0x100, 0x200); all &= pass(0x400, 0x200) == (i < 8 ? 0x3Fu : 0x7u << ((i - 8) % 2 * 3)); }
    CHECK(all, "two cubes keep their own turns");
    mem[0x528] = 1; all = true;
    for (int i = 0; i < 30; i++) { fr++; all &= pass(0x600, 0x500) == 0x3F; }
    CHECK(all, "a self-filtering renderer is never split");
    return bad != 0;
}
'''


def main():
    ok = True
    targets = json.loads((ROOT / "config/targets.json").read_text())
    for name in ("BCUS98114-v104", "BCUS98114-v211"):
        listed = any(fn == "gt5p_reflect_face" for _, fn in targets[name].get("ppu_native_hooks", []))
        print("PASS" if listed else "FAIL", f"{name} lists the hook")
        ok &= listed
    clang = Path(os.environ.get("ProgramFiles", "C:/Program Files")) / "LLVM/bin/clang-cl.exe"
    vcvars = r"C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"
    with tempfile.TemporaryDirectory(prefix="reflect_") as tmp:
        tmp = Path(tmp)
        (tmp / "t.cpp").write_text(HARNESS)
        inc = " ".join(f'/I"{p}"' for p in (ROOT / "src", RUNTIME / "runtime/ppu", RUNTIME / "include"))
        (tmp / "b.cmd").write_text(f'@call "{vcvars}" >nul\n@"{clang}" /nologo /std:c++17 /O1 /EHsc /W3 -Wno-everything {inc} '
                                   f'"{tmp / "t.cpp"}" "{ROOT / "src/gt5p_reflect.cpp"}" /Fo"{tmp}\\\\" /Fe"{tmp / "t.exe"}"\n')
        if subprocess.run(["cmd", "/c", str(tmp / "b.cmd")], cwd=tmp).returncode:
            print("FAIL compile")
            return 1
        ok &= subprocess.run([str(tmp / "t.exe")]).returncode == 0
    print("reflect_faces:", "PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
