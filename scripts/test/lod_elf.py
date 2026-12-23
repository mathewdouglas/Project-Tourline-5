"""Run src/gt5p_lod.cpp's own discovery on real GT5 executables.

    python scripts/test/lod_elf.py EMAIN.ELF [EMAIN.ELF ...]

Compiles the shipped source against a harness that loads the executable into a
flat image, and prints what it found. Fails when anything is missing: the car
render calls, the level words, the environment push, the crowd, the window
effect's gate, the extra lights' shadow count and the roughest-level bit.
"""
import os
import pathlib
import subprocess
import sys
import tempfile

REPO = pathlib.Path(__file__).resolve().parents[2]
RT = pathlib.Path(os.environ.get("PS3RECOMP_DIR") or REPO / "scratch" / "runtime")

HARNESS = r"""
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <windows.h>
#include "ppu_context.h"
#include "gt5p_lod.h"
typedef struct { uint64_t addr; void (*func)(ppu_context*); const char* name; } func_entry;
extern "C" {
uint8_t* vm_base = nullptr;
PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*) = nullptr;
func_entry function_table[4000000];
uint64_t function_table_count;
void ppu_register_function(uint64_t, void (*)(ppu_context*)) {}
}
static uint64_t be(const uint8_t* p, int n) { uint64_t v = 0; while (n--) v = v << 8 | *p++; return v; }
static void none(ppu_context*) {}
/* The game reserves all 4 GiB: a stray read there sees zeros, so report it and carry on. */
static LONG CALLBACK fault(EXCEPTION_POINTERS* e) {
    if (e->ExceptionRecord->ExceptionCode != EXCEPTION_ACCESS_VIOLATION) return EXCEPTION_CONTINUE_SEARCH;
    const uint64_t a = e->ExceptionRecord->ExceptionInformation[1] - (uint64_t)vm_base;
    if (a >> 32) return EXCEPTION_CONTINUE_SEARCH;
    fprintf(stderr, "stray access at 0x%08llX\n", (unsigned long long)a);
    return VirtualAlloc(vm_base + a, 1, MEM_COMMIT, PAGE_READWRITE) ? EXCEPTION_CONTINUE_EXECUTION : EXCEPTION_CONTINUE_SEARCH;
}
int main(int, char** v) {
    vm_base = (uint8_t*)VirtualAlloc(nullptr, 1ull << 32, MEM_RESERVE, PAGE_READWRITE);
    if (!vm_base || !VirtualAlloc(vm_base, 0x02100000, MEM_COMMIT, PAGE_READWRITE)) return 3;
    AddVectoredExceptionHandler(1, fault);
    FILE* f = fopen(v[1], "rb"); if (!f) return 2;
    std::vector<uint8_t> d; fseek(f, 0, SEEK_END); d.resize(ftell(f)); rewind(f);
    fread(d.data(), 1, d.size(), f); fclose(f);
    const uint64_t ph = be(&d[32], 8); const int sz = (int)be(&d[54], 2), n = (int)be(&d[56], 2);
    std::vector<uint32_t> code;
    for (int i = 0; i < n; i++) {
        const uint8_t* p = &d[ph + (uint64_t)i * sz];
        const uint64_t off = be(p + 8, 8), va = be(p + 16, 8), fs = be(p + 32, 8);
        if (be(p, 4) != 1 || !fs || va + fs > 0x02000000) continue;
        memcpy(vm_base + va, &d[off], fs);
        /* Every aligned word that could name code: the lifted table stands in for these. */
        for (uint64_t a = 0; a + 4 <= fs; a += 4) {
            const uint32_t w = (uint32_t)be(&d[off + a], 4);
            if (w >= 0x10000 && w < 0x02000000 && !(w & 3)) code.push_back(w);
            if ((w >> 26) == 18 && !(w & 2)) {   /* and every branch target */
                int32_t o = (int32_t)(w & 0x03FFFFFC); if (o & 0x02000000) o -= 0x04000000;
                code.push_back((uint32_t)(va + a) + (uint32_t)o);
            }
        }
    }
    std::sort(code.begin(), code.end()); code.erase(std::unique(code.begin(), code.end()), code.end());
    for (uint32_t c : code) if (function_table_count < 4000000) function_table[function_table_count++] = {c, none, ""};
    gt5p_lod_init();
}
"""


def main(paths):
    vswhere = r"C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe"
    vs = subprocess.check_output([vswhere, "-latest", "-property", "installationPath"], text=True).strip()
    bad = 0
    with tempfile.TemporaryDirectory() as td:
        td = pathlib.Path(td)
        (td / "h.cpp").write_text(HARNESS, encoding="utf-8")
        incs = " ".join(f'-I"{p}"' for p in (REPO / "src", RT / "include", RT / "runtime/ppu", RT / "runtime/memory", RT / "runtime/syscalls"))
        (td / "b.bat").write_text(
            f'@call "{vs}\\VC\\Auxiliary\\Build\\vcvars64.bat" >nul\n@set "PATH=C:\\Program Files\\LLVM\\bin;%PATH%"\n'
            f'@clang-cl /nologo /EHsc /O2 -std:c++20 -MD /utf-8 -D_CRT_SECURE_NO_WARNINGS {incs} "{td / "h.cpp"}" '
            f'"{REPO / "src/gt5p_lod.cpp"}" /Fo"{td}\\\\" /Fe:"{td / "h.exe"}"\n', encoding="utf-8")
        subprocess.run(["cmd", "/c", str(td / "b.bat")], check=True, stdout=subprocess.DEVNULL)
        for p in paths:
            r = subprocess.run([str(td / "h.exe"), p], capture_output=True, text=True)
            print(f"{p} (exit {r.returncode & 0xffffffff:#x})", r.stderr, sep="\n")
            out = r.stderr
            ok = r.returncode == 0 and "cars=4/4" in out and "env_slots=0" not in out
            ok = ok and "=0x00000000" not in out and "light-shadows=+0x0 " not in out and "manager 0x0)" not in out and "no-mirror=+0x37C" in out
            print("PASS" if ok else "FAIL")
            bad += not ok
    return bad


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]) if len(sys.argv) > 1 else __doc__)
