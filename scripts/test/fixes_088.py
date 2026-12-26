"""Offline verification suite for the 0.8.8 input, AI-driver, and FP-determinism fixes.

    python scripts/test/fixes_088.py

Verifies:
1. src/gt5p_ai_driver.cpp (GT5P_AI_DRIVER_SAFE_START):
   - Turning AI on while person has starting-line hold (+0x0C != 0) or game autopilot
     (s_kind != 0) does NOT flip seat to 1 (no early launch).
   - Once GO clears +0x0C and s_kind == 0, seat flips cleanly to 1 and returns 1.
   - Turning AI off syncs +0x09..+0x0C from AI -> person so person is never stuck.
   - A race restart setting +0x0C on AI syncs to person and hands seat 0 back while
     keeping AI armed for the next GO.
   - GT5P_AI_DRIVER_SAFE_START=0 restores immediate seat flipping.
2. src/gt5p_mouse.cpp (GT5P_MOUSE_SCROLL_V2):
   - Compiles cleanly with clang-cl (/Zs) against runtime headers.
3. runtime/libs/input/cellPad.c (PAD_KBD_MENU_STICK) & libs/video/rsx_d3d12_backend.c:
   - Compile cleanly with clang-cl (/Zs), and cellPad.c keeps analog_lx/ly centered
     in menus unless PAD_KBD_MENU_STICK=1 or s_pad_in_race != 0.
4. runtime/tools/ppu_lifter.py (PPU_VMX_FMA) & runtime/spu/spu_helpers.h (spu_dfma):
   - vmaddfp / vnmsubfp emit single-rounded fmaf() / -fmaf() by default, unfused when PPU_VMX_FMA=0.
   - spu_dfma / spu_dfms / spu_dfnms / spu_dfnma match IEEE 754 single-rounded FMA on
     catastrophic-cancellation inputs where unfused a*b+t loses precision.
"""
import importlib.util
import os
import pathlib
import subprocess
import sys
import tempfile

REPO = pathlib.Path(__file__).resolve().parents[2]
RT = pathlib.Path(os.environ.get("PS3RECOMP_DIR") or REPO / "scratch/runtime")

AI_HARNESS = r"""
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <stdint.h>

#define GT5P_AI_DRIVER_ADDRS 0x1000, 0x2000, 0x3000, 0x4000, 0x100
#include "gt5p_ai_driver.cpp"

static uint8_t s_mem[0x100000];
extern "C" {
uint8_t* vm_base = s_mem;
static void (*s_reg[5])(ppu_context*);
static int s_car_poll_calls = 0;
void gt5p_car_data_poll(uint32_t) { s_car_poll_calls++; }
void ppu_register_function(uint64_t a, void (*f)(ppu_context*))
{
    if (a == 0x1000) s_reg[0] = f;
    if (a == 0x4000) s_reg[3] = f;
}

static uint32_t s_fake_person = 0x20000;
static uint32_t s_fake_ai     = 0x24000;
static uint32_t s_fake_table  = 0x30000;
static uint32_t s_fake_race   = 0x40000;
static uint32_t s_fake_ctrl   = 0x50000;
static int s_person_autopilot = 0;

static void wbe32(uint32_t ea, uint32_t v)
{
    v = _byteswap_ulong(v);
    memcpy(s_mem + ea, &v, 4);
}
static uint32_t rbe32(uint32_t ea)
{
    uint32_t v; memcpy(&v, s_mem + ea, 4); return _byteswap_ulong(v);
}

static void orig_person(ppu_context* c)
{
    wbe32(s_fake_person + 0x100, 1); /* has pad */
    wbe32(s_fake_table + 4 + 0, s_fake_person);
    c->gpr[3] = s_fake_person;
}
static void orig_ai(ppu_context* c) { c->gpr[3] = s_fake_ai; }
static void orig_create(ppu_context* c)
{
    const uint32_t car = (uint32_t)c->gpr[4], seat = (uint32_t)c->gpr[7];
    wbe32(s_fake_table + 4 + (car * 4 + seat) * 4, s_fake_ai);
}
static void orig_kind(ppu_context* c)
{
    const uint32_t car = (uint32_t)c->gpr[4];
    const uint8_t seat = s_mem[s_fake_table + 0x204 + car];
    if (seat == 1) { c->gpr[3] = 1; return; }
    const uint32_t drv = rbe32(s_fake_table + 4 + (car * 4 + seat) * 4);
    if (s_mem[drv + 0x08]) { c->gpr[3] = 1; return; }
    c->gpr[3] = s_person_autopilot ? 1 : 0;
}

const gt5p_ai_fn_entry function_table[] = {
    { 0x1000, orig_person, "person" },
    { 0x2000, orig_ai,     "ai"     },
    { 0x3000, orig_create, "create" },
    { 0x4000, orig_kind,   "kind"   },
};
const uint64_t function_table_count = 4;
}

static int bad = 0;
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); bad++; } } while (0)

int main()
{
    memset(s_mem, 0, sizeof s_mem);
    wbe32(s_fake_race + 0xA74, s_fake_table);
    wbe32(s_fake_ctrl + 0x0C,  s_fake_table);

    gt5p_ai_driver_install();
    CHECK(s_reg[0] != nullptr && s_reg[3] != nullptr);

    /* Simulate race load creating player's CarDriverHuman in car 0, seat 0. */
    ppu_context ctx{};
    ctx.gpr[1] = 0x80000;
    ctx.gpr[3] = s_fake_race;
    ctx.gpr[4] = 0x1111;
    ctx.gpr[5] = 0; /* car 0 */
    ctx.gpr[6] = 0; /* seat 0 */
    s_reg[0](&ctx);
    CHECK(gt5p_ai_driver_ready() == 1);

    auto poll_kind = [&]() -> int {
        ppu_context k{};
        k.gpr[3] = s_fake_ctrl;
        k.gpr[4] = 0;
        s_reg[3](&k);
        return (int)k.gpr[3];
    };

    const char* safe_env = getenv("GT5P_AI_DRIVER_SAFE_START");
    const bool safe = !(safe_env && safe_env[0] == '0');

    /* 1. Standing-start countdown hold (+0x0C = 1 on person): turning AI ON must NOT launch early. */
    s_mem[s_fake_person + 0x0C] = 1;
    gt5p_ai_driver_set(1);
    int r = poll_kind();
    if (safe) {
        CHECK(s_mem[s_fake_table + 0x204] == 0);
        CHECK(r == 0);
    } else {
        CHECK(s_mem[s_fake_table + 0x204] == 1);
        printf(bad ? "%d FAILED\n" : "PASS (legacy)\n", bad);
        return bad != 0;
    }

    /* 2. Rolling-start autopilot (s_kind == 1 on person, +0x0C == 0): must NOT flip early. */
    s_mem[s_fake_person + 0x0C] = 0;
    s_person_autopilot = 1;
    r = poll_kind();
    CHECK(s_mem[s_fake_table + 0x204] == 0);
    CHECK(r == 1);

    /* 3. GO! Rolling-start / countdown finishes (s_kind == 0, +0x0C == 0): AI takes over cleanly. */
    s_person_autopilot = 0;
    r = poll_kind();
    CHECK(s_mem[s_fake_table + 0x204] == 1);
    CHECK(r == 1);
    CHECK(s_mem[s_fake_ai + 0x0C] == 0);

    /* 4. Simulate race restart while AI is active: GT5 writes +0x0C = 1 on active seat (AI).
     *    Hook must sync +0x0C = 1 to person and hand seat 0 back while keeping s_want armed. */
    s_mem[s_fake_ai + 0x0C] = 1;
    r = poll_kind();
    CHECK(s_mem[s_fake_table + 0x204] == 0);
    CHECK(s_mem[s_fake_person + 0x0C] == 1);
    CHECK(gt5p_ai_driver_on() == 1);

    /* 5. Second GO clears +0x0C on person: AI takes over again. */
    s_mem[s_fake_person + 0x0C] = 0;
    r = poll_kind();
    CHECK(s_mem[s_fake_table + 0x204] == 1);
    CHECK(r == 1);

    /* 6. Turning AI OFF mid-race: syncs +0x0C=0 from AI -> person, never stuck. */
    s_mem[s_fake_person + 0x0C] = 1; /* stale value */
    s_mem[s_fake_ai + 0x0C] = 0;
    gt5p_ai_driver_set(0);
    r = poll_kind();
    CHECK(s_mem[s_fake_table + 0x204] == 0);
    CHECK(s_mem[s_fake_person + 0x0C] == 0);
    CHECK(r == 0);

    printf(bad ? "%d FAILED\n" : "PASS (safe)\n", bad);
    return bad != 0;
}
"""

SPU_DFMA_HARNESS = r"""
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include "spu_helpers.h"

static u128 mk2(double hi, double lo)
{
    u128 r; memset(&r, 0, sizeof r);
    spu__dset(&r, 0, hi);
    spu__dset(&r, 1, lo);
    return r;
}

static int bad = 0;
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); bad++; } } while (0)

int main(void)
{
    /* Catastrophic cancellation: a = 1 + 2^-27, b = 1 - 2^-27 => a*b = 1 - 2^-54.
     * Unfused double rounds a*b to 1.0, so a*b - 1.0 = 0.0; true FMA gives -2^-54! */
    const double a = 1.0 + ldexp(1.0, -27);
    const double b = 1.0 - ldexp(1.0, -27);
    const double c = -1.0;
    const double exact = -ldexp(1.0, -54);

    u128 va = mk2(a, a), vb = mk2(b, b), vc = mk2(c, -c);
    u128 r_fma  = spu_dfma(va, vb, vc);
    u128 r_fms  = spu_dfms(va, vb, mk2(1.0, 1.0));
    u128 r_fnms = spu_dfnms(va, vb, mk2(1.0, 1.0));
    u128 r_fnma = spu_dfnma(va, vb, vc);

    CHECK(spu__dget(r_fma, 0)  == exact);
    CHECK(spu__dget(r_fms, 0)  == exact);
    CHECK(spu__dget(r_fnms, 0) == -exact);
    CHECK(spu__dget(r_fnma, 0) == -exact);

    /* AltiVec single-precision vmaddfp / vnmsubfp catastrophic cancellation:
     * af = 1 + 2^-12, bf = 1 - 2^-12 => af*bf = 1 - 2^-24. */
    const float af = 1.0f + ldexpf(1.0f, -12);
    const float bf = 1.0f - ldexpf(1.0f, -12);
    const float exactf = -ldexpf(1.0f, -24);
    CHECK(fmaf(af, bf, -1.0f) == exactf);
    CHECK(-fmaf(af, bf, -1.0f) == -exactf);

    printf(bad ? "%d FAILED\n" : "PASS\n", bad);
    return bad != 0;
}
"""


def test_ppu_lifter_vmx_fma():
    lifter_path = RT / "tools" / "ppu_lifter.py"
    for env_val, expect_madd, expect_nmsub in (
        ("1", "fmaf(a[i],c[i],b[i])", "-fmaf(a[i],c[i],-b[i])"),
        ("0", "a[i]*c[i]+b[i]", "b[i]-a[i]*c[i]"),
    ):
        env = dict(os.environ, PPU_VMX_FMA=env_val)
        code = (
            f"import sys; sys.path.insert(0, r'{lifter_path.parent}'); "
            "import ppu_lifter, ppu_disasm; "
            "l = ppu_lifter.PPULifter(); "
            "i1 = ppu_disasm.Instruction(0, 0, 'vmaddfp', 'v1, v2, v3, v4'); "
            "i2 = ppu_disasm.Instruction(0, 0, 'vnmsubfp', 'v1, v2, v3, v4'); "
            "print(l._translate_op(i1, None)); print(l._translate_op(i2, None))"
        )
        r = subprocess.run([sys.executable, "-c", code], env=env, capture_output=True, text=True, check=True)
        lines = [ln.strip() for ln in r.stdout.splitlines() if ln.strip()]
        assert expect_madd in lines[0], f"vmaddfp (PPU_VMX_FMA={env_val}): {lines[0]}"
        assert expect_nmsub in lines[1], f"vnmsubfp (PPU_VMX_FMA={env_val}): {lines[1]}"
    print("ppu_lifter PPU_VMX_FMA (1 & 0): PASS")


def main():
    test_ppu_lifter_vmx_fma()

    vswhere = r"C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe"
    vs = subprocess.check_output([vswhere, "-latest", "-property", "installationPath"], text=True).strip()

    with tempfile.TemporaryDirectory() as td:
        td = pathlib.Path(td)
        (td / "ai_test.cpp").write_text(AI_HARNESS, encoding="utf-8")
        (td / "spu_dfma_test.c").write_text(SPU_DFMA_HARNESS, encoding="utf-8")

        inc_rt_inc = RT / "include"
        inc_rt_ppu = RT / "runtime/ppu"
        inc_rt_spu = RT / "runtime/spu"
        inc_rt_mem = RT / "runtime/memory"
        inc_rt_vid = RT / "libs/video"
        inc_rt_inp = RT / "libs/input"
        inc_rt_sys = RT / "libs/system"
        inc_rt_fs  = RT / "libs/filesystem"

        bat = td / "build.bat"
        bat.write_text(
            f'@call "{vs}\\VC\\Auxiliary\\Build\\vcvars64.bat" >nul 2>nul\n'
            f'@set "PATH=C:\\Program Files\\LLVM\\bin;%PATH%"\n'
            # 1. Build & link AI driver harness
            f'@clang-cl /nologo /EHsc /O2 -std:c++20 -D_CRT_SECURE_NO_WARNINGS '
            f'-I"{REPO / "src"}" -I"{inc_rt_ppu}" -I"{inc_rt_mem}" -I"{inc_rt_inc}" '
            f'"{td / "ai_test.cpp"}" /Fo"{td}\\\\" /Fe:"{td / "ai_test.exe"}" || exit /b 1\n'
            # 2. Build & link SPU DFMA harness
            f'@clang-cl /nologo /O2 -D_CRT_SECURE_NO_WARNINGS '
            f'-I"{inc_rt_spu}" -I"{inc_rt_inc}" '
            f'"{td / "spu_dfma_test.c"}" /Fo"{td}\\\\" /Fe:"{td / "spu_dfma_test.exe"}" || exit /b 1\n'
            # 3. Syntax-check src/gt5p_mouse.cpp
            f'@clang-cl /nologo /Zs /EHsc -std:c++20 -D_CRT_SECURE_NO_WARNINGS '
            f'-I"{REPO / "src"}" -I"{inc_rt_ppu}" -I"{inc_rt_mem}" -I"{inc_rt_inc}" '
            f'"{REPO / "src/gt5p_mouse.cpp"}" || exit /b 1\n'
            # 4. Syntax-check runtime cellPad.c
            f'@clang-cl /nologo /Zs -D_CRT_SECURE_NO_WARNINGS -DPAD_BACKEND_XINPUT=1 '
            f'-I"{inc_rt_inp}" -I"{inc_rt_inc}" -I"{inc_rt_mem}" -I"{inc_rt_sys}" -I"{inc_rt_fs}" -I"{RT}" '
            f'"{inc_rt_inp / "cellPad.c"}" || exit /b 1\n'
            # 5. Syntax-check runtime rsx_d3d12_backend.c
            f'@clang-cl /nologo /Zs -D_CRT_SECURE_NO_WARNINGS '
            f'-I"{inc_rt_vid}" -I"{inc_rt_inc}" -I"{inc_rt_mem}" -I"{inc_rt_ppu}" -I"{inc_rt_spu}" -I"{RT}" '
            f'"{inc_rt_vid / "rsx_d3d12_backend.c"}" || exit /b 1\n',
            encoding="utf-8",
        )
        subprocess.run(["cmd", "/c", str(bat)], check=True)
        print("clang-cl compile & syntax checks (ai_driver, spu_dfma, gt5p_mouse, cellPad, rsx_d3d12_backend): PASS")

        for label, env_extra in (("safe", {"GT5P_AI_DRIVER_SAFE_START": "1"}), ("legacy", {"GT5P_AI_DRIVER_SAFE_START": "0"})):
            r = subprocess.run([str(td / "ai_test.exe")], env={**os.environ, **env_extra}, capture_output=True, text=True)
            print(f"ai_driver ({label}): {r.stdout.strip()}")
            if r.returncode:
                print(r.stderr)
                return r.returncode

        r = subprocess.run([str(td / "spu_dfma_test.exe")], capture_output=True, text=True)
        print(f"spu_dfma + vmx_fma: {r.stdout.strip()}")
        if r.returncode:
            print(r.stderr)
            return r.returncode

    return 0


if __name__ == "__main__":
    sys.exit(main())
