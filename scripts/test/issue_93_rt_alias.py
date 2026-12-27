"""Regression test for #93 (standard cars at the dealer: rainbow noise, black car until a pop-in).

Compiles the backend's real alias check (tex_guest_bytes, rt_page_hash, off_rt_guest_moved,
rsx_aa_factor) against synthetic guest memory and checks:
  - a texture over a target not drawn this frame stays the target while its guest bytes are
    unchanged, and falls back to guest memory once something writes them (RSX_RT_ALIAS_GUEST);
  - a target drawn this frame always wins, and a new draw takes a new baseline;
  - writes outside the texture's pages do not count.
Also checks the write-back of an evicted target skips bytes a newer target covers
(RSX_RT_WB_NEWER) and that both switches are wired to all three alias lookups.
Needs the runtime with this repo's patch applied: PS3RECOMP_DIR or ../ps3recomp-tourline5.
"""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'diag'))
from backend_text import backend_text  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
RUNTIME = Path(os.environ.get("PS3RECOMP_DIR", ROOT.parent / "ps3recomp-tourline5"))


def cut(text, start, end):
    i = text.index(start)
    return text[i:text.index(end, i)]


def main():
    be = backend_text(RUNTIME)
    for env in ("RSX_RT_ALIAS_GUEST", "RSX_RT_WB_NEWER"):
        assert f'getenv("{env}")' in be, f"missing {env} switch"
    # All three texture-over-target lookups go through the check.
    assert be.count("off_rt_guest_moved(") == 4, "expected the definition plus three call sites"
    assert "if (!kind) rt = off_rt_find_in(raw, &px, &py);\n                      if (!kind && rt >= 0 && off_rt_guest_moved(" in be
    # Write-back skips bytes a more recently drawn target covers.
    wb = cut(be, "static void off_rt_evict_writeback(int slot)", "/* Free a target as eviction does")
    assert "o->last_use <= r->last_use) continue;" in wb and "if (skip) continue;" in wb

    helpers = (cut(be, "static void rsx_aa_factor(u32 aa, u32* ax, u32* ay)\n{", "/* The target whose guest-memory extent")
               + cut(be, "static u32 tex_guest_bytes(", "/* The draw's border-addressed units"))
    work = Path(tempfile.mkdtemp(prefix="test-93-", dir=ROOT / "scratch"))
    try:
        (work / "alias.inc").write_text(helpers, encoding="utf-8")
        (work / "test.c").write_text(r'''
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
typedef uint8_t u8; typedef uint32_t u32; typedef uint64_t u64;
typedef struct { u32 off, w, h, pitch, aa, ls, gw, gh; int used; u64 last_use;
                 u64* pg_h; u64* pg_f; u32 pg_n, pg_off; u64 pg_chk_frame; u32 pg_chk_p0, pg_chk_p1; int pg_chk_res; } OffRT;
static struct { OffRT off_rt[4]; u64 frame_count; } s_d3d;
uint8_t* vm_base;
u32 cellGcmResolveLocated(int local, u32 off) { (void)local; return 0xC0000000u + off; }
#include "alias.inc"
static int fails = 0;
#define EXPECT(c, m) do { if (!(c)) { printf("FAIL: %s\n", m); fails++; } } while (0)
int main(void)
{
    u8* buf = (u8*)calloc(8u << 20, 1);
    vm_base = buf - 0xC0000000ull;
    OffRT* r = &s_d3d.off_rt[0];
    r->off = 0x100000; r->w = 256; r->h = 512; r->pitch = 1024; r->last_use = 10;
    const u32 tex = 0xC0100000u + 0x2000u, n = tex_guest_bytes(0x85, 64, 4);
    EXPECT(n == 1024, "A8R8G8B8 64x4 is 1 KB");
    EXPECT(tex_guest_bytes(0x86, 64, 64) == 2048, "DXT1 64x64 is 2 KB");
    EXPECT(tex_guest_bytes(0xA5, 256, 512) == 512u * 1024u, "linear A8R8G8B8 256x512");
    s_d3d.frame_count = 11; EXPECT(!off_rt_guest_moved(0, tex, n), "first look takes the baseline");
    s_d3d.frame_count = 12; EXPECT(!off_rt_guest_moved(0, tex, n), "unchanged guest bytes keep the target");
    buf[0x100000 + 0x2000 + 640] ^= 0x5A;   /* the CPU loads a texture there */
    s_d3d.frame_count = 13; EXPECT(off_rt_guest_moved(0, tex, n), "changed guest bytes drop the alias");
    EXPECT(off_rt_guest_moved(0, tex, n), "same frame, same answer");
    r->used = 1; EXPECT(!off_rt_guest_moved(0, tex, n), "a target drawn this frame wins");
    r->used = 0; r->last_use = 14;          /* drawn again: the GPU wrote it after the CPU */
    s_d3d.frame_count = 14; EXPECT(!off_rt_guest_moved(0, tex, n), "a new draw takes a new baseline");
    s_d3d.frame_count = 15; EXPECT(!off_rt_guest_moved(0, tex, n), "and keeps it");
    buf[0x100000 + 0x40000] ^= 0x5A;        /* elsewhere in the target */
    s_d3d.frame_count = 16; EXPECT(!off_rt_guest_moved(0, tex, n), "writes outside the texture's pages do not count");
    EXPECT(!off_rt_guest_moved(0, 0xC0000000u, n), "a texture before the target is not checked");
    if (!fails) printf("ok\n");
    return fails != 0;
}
''', encoding="utf-8")
        (work / "build.cmd").write_text(
            f'@echo off\n'
            f'call "C:\\Program Files\\Microsoft Visual Studio\\2022\\Community\\VC\\Auxiliary\\Build\\vcvars64.bat" >nul\n'
            f'if errorlevel 1 exit /b 1\n'
            f'"C:\\Program Files\\LLVM\\bin\\clang-cl.exe" /nologo /TC /O2 /MD /D_CRT_SECURE_NO_WARNINGS '
            f'-Wno-unused-function /I"{work}" /Fo"{work}/test.obj" /Fe"{work}/test.exe" "{work}/test.c"\n',
            encoding="ascii")
        subprocess.run(["cmd", "/c", str(work / "build.cmd")], check=True)
        env = dict(os.environ); env.pop("RSX_RT_ALIAS_GUEST", None)
        subprocess.run([str(work / "test.exe")], check=True, env=env)
    finally:
        shutil.rmtree(work, ignore_errors=True)
    print("[PASS] #93 texture-over-target alias follows guest writes; write-back skips newer targets")


if __name__ == "__main__":
    main()
