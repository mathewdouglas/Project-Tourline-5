"""Offline unit test for src/gt5p_vm_check.h (lock-free bitmap + SSE2 scanner).

    python scripts/test/vm_check_light.py
"""
import os
import pathlib
import subprocess
import sys
import tempfile

REPO = pathlib.Path(__file__).resolve().parents[2]
HARNESS = r"""
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <vector>
#include <intrin.h>

/* Provide minimal stand-in for vm_pages.h symbols so both bitmap and fallback paths are tested. */
#include "gt5p_vm_check.h"

static int bad = 0;
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); bad++; } } while (0)

int main()
{
    /* Reserve 4 MiB, commit only pages 1, 2, 5 (64 KiB pages) to simulate lazy VM commit. */
    const size_t total = 4u * 1024u * 1024u;
    uint8_t* base = (uint8_t*)VirtualAlloc(nullptr, total, MEM_RESERVE, PAGE_NOACCESS);
    CHECK(base != nullptr);
    if (!base) return 1;

    const uint32_t committed_pages[] = { 1, 2, 5 };
    for (uint32_t p : committed_pages) {
        void* r = VirtualAlloc(base + ((size_t)p << 16), 0x10000, MEM_COMMIT, PAGE_READWRITE);
        CHECK(r != nullptr);
    }

    const uint32_t vt = 0x016F34B0u;
    const uint32_t be = _byteswap_ulong(vt);
    /* Place matches at unaligned-to-16 offsets, 16-byte boundaries, page end, and across pages. */
    const uint32_t expected[] = {
        0x10000u + 0u,
        0x10000u + 4u,
        0x10000u + 12u,
        0x10000u + 16u,
        0x10000u + 28u,
        0x10000u + 0xFFFCu,
        0x20000u + 0u,
        0x20000u + 0x1234u,
        0x50000u + 0x8004u,
        0x50000u + 0xFFFCu,
    };
    for (uint32_t a : expected) memcpy(base + a, &be, 4);

    /* Test 1: VirtualQuery fallback path (uncommitted pages 0, 3, 4, 6..63 must NOT fault). */
    std::vector<uint32_t> hits;
    gt5p_vm::scan_range_be32(base, 0x10000u, total, be, [&](uint32_t h) { hits.push_back(h); return true; });
    CHECK(hits.size() == sizeof(expected) / sizeof(expected[0]));
    for (size_t i = 0; i < hits.size() && i < sizeof(expected) / sizeof(expected[0]); i++)
        CHECK(hits[i] == expected[i]);

    /* Test 2: Early stop cap. */
    std::vector<uint32_t> capped;
    gt5p_vm::scan_range_be32(base, 0x10000u, total, be, [&](uint32_t h) {
        capped.push_back(h);
        return capped.size() < 4;
    });
    CHECK(capped.size() == 4 && capped[3] == expected[3]);

    /* Test 3: readable() across committed vs uncommitted pages. */
    CHECK(gt5p_vm::readable(base, 0x10000u, 0x20000u));       /* pages 1+2 contiguous */
    CHECK(!gt5p_vm::readable(base, 0x10000u, 0x20004u));      /* crosses into uncommitted page 3 */
    CHECK(!gt5p_vm::readable(base, 0x30000u, 4u));            /* uncommitted page 3 */
    CHECK(gt5p_vm::readable(base, 0x50000u, 0x10000u));       /* committed page 5 */
    CHECK(!gt5p_vm::readable(base, 0x00000u, 4u));            /* below min_ea */

    /* Test 3b: a write needs a page that may be written, with the list of pages too. */
    auto writable = [&]() {
        DWORD old;
        CHECK(gt5p_vm::readable(base, 0x50000u, 4u, true));
        CHECK(!gt5p_vm::readable(base, 0x30000u, 4u, true));
        VirtualProtect(base + 0x50000u, 0x10000, PAGE_READONLY, &old);
        CHECK(gt5p_vm::readable(base, 0x50000u, 4u) && !gt5p_vm::readable(base, 0x50000u, 4u, true));
        VirtualProtect(base + 0x50000u, 0x10000, PAGE_READWRITE, &old);
    };
    writable();

#if GT5P_VM_HAS_BITMAP
    /* Test 4: Bitmap exact path (g_vm_pages_exact = 1, zero VirtualQuery syscalls). */
    g_vm_pages_exact = 1;
    for (uint32_t p : committed_pages) vm_page_note(p);
    hits.clear();
    gt5p_vm::scan_range_be32(base, 0x10000u, total, be, [&](uint32_t h) { hits.push_back(h); return true; });
    CHECK(hits.size() == sizeof(expected) / sizeof(expected[0]));
    for (size_t i = 0; i < hits.size() && i < sizeof(expected) / sizeof(expected[0]); i++)
        CHECK(hits[i] == expected[i]);
    CHECK(gt5p_vm::readable(base, 0x10000u, 0x20000u));
    CHECK(!gt5p_vm::readable(base, 0x10000u, 0x20004u));
    CHECK(!gt5p_vm::readable(base, 0x30000u, 4u));
    CHECK(gt5p_vm::readable(base, 0x50000u, 0x10000u));
    writable();
#endif

    VirtualFree(base, 0, MEM_RELEASE);
    printf(bad ? "%d FAILED\n" : "PASS\n", bad);
    return bad != 0;
}
"""


def main():
    vswhere = r"C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe"
    vs = subprocess.check_output([vswhere, "-latest", "-property", "installationPath"], text=True).strip()
    rt_mem = pathlib.Path(os.environ.get("PS3RECOMP_DIR") or REPO / "scratch/runtime") / "runtime/memory"
    inc_rt = f'-I"{rt_mem}"' if rt_mem.is_dir() else ""
    with tempfile.TemporaryDirectory() as td:
        td = pathlib.Path(td)
        (td / "h.cpp").write_text(HARNESS, encoding="utf-8")
        for label, extra in (("fallback", ""), ("bitmap", inc_rt)):
            if label == "bitmap" and not inc_rt:
                continue
            bat = td / f"b_{label}.bat"
            exe = td / f"h_{label}.exe"
            bat.write_text(
                f'@call "{vs}\\VC\\Auxiliary\\Build\\vcvars64.bat" >nul 2>nul\n'
                f'@set "PATH=C:\\Program Files\\LLVM\\bin;%PATH%"\n'
                f'@clang-cl /nologo /EHsc /O2 -std:c++20 -D_CRT_SECURE_NO_WARNINGS -I"{REPO / "src"}" {extra} '
                f'"{td / "h.cpp"}" /Fo"{td}\\\\" /Fe:"{exe}"\n',
                encoding="utf-8",
            )
            subprocess.run(["cmd", "/c", str(bat)], check=True)
            r = subprocess.run([str(exe)], capture_output=True, text=True)
            print(f"{label}: {r.stdout.strip()}")
            if r.returncode:
                return r.returncode
    return 0


if __name__ == "__main__":
    sys.exit(main())
