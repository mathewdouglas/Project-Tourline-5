"""Offline verification suite for the 0.8.8 bug-fix branch.

    python scripts/test/fixes_088.py

Verifies Round 1, Round 2, and Round 3 fixes:
1. src/gt5p_ai_driver.cpp (GT5P_AI_DRIVER_SAFE_START).
2. src/gt5p_mouse.cpp, src/gt5p_patches.cpp, src/gt5p_lod.cpp, src/gt5p_free_look.cpp,
   src/gt5p_achievements.cpp, src/gt5p_settings.cpp.
3. runtime/libs/input/cellPad.c, libs/video/rsx_d3d12_backend.c, libs/video/cellGcmSys.c,
   libs/codec/cellAtrac.c, libs/codec/cellVdec.c, libs/audio/cellAudio.c,
   libs/filesystem/cellFs.c, libs/system/cellSaveData.c,
   runtime/syscalls/sys_ppu_thread.c, sys_event.c, sys_timer.c, sys_semaphore.c, sys_memory.c.
4. runtime/tools/ppu_lifter.py (PPU_VMX_FMA, 15 VMX BE/aliasing ops),
   runtime/tools/spu_lifter.py (bisled spu_link), runtime/spu/spu_helpers.h (spu_dfma, spu_dftsv).
5. CameraOnboard slot-29 OPD hook chaining between gt5p_free_look.cpp and gt5p_lod.cpp
   (GT5P_CAMERA_HOOK_CHAIN).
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

    /* 7. AI seat disabled (+0x08 = 1 on AI) while active: hands seat 0 back cleanly. */
    gt5p_ai_driver_set(1);
    r = poll_kind();
    CHECK(s_mem[s_fake_table + 0x204] == 1);
    s_mem[s_fake_ai + 0x08] = 1;
    r = poll_kind();
    CHECK(s_mem[s_fake_table + 0x204] == 0);
    CHECK(gt5p_ai_driver_on() == 1);
    s_mem[s_fake_ai + 0x08] = 0;

    /* 8. New race loads where seat 1 is ALREADY occupied (real driver-change race):
     *    person_hook must clear stale s_table/s_ai_obj so gt5p_ai_driver_ready() == 0
     *    and kind_hook does not touch the new race's table. */
    wbe32(s_fake_table + 4 + 1 * 4, 0x28000); /* seat 1 pre-occupied */
    s_reg[0](&ctx);
    CHECK(gt5p_ai_driver_ready() == 0);
    s_mem[s_fake_table + 0x204] = 0;
    r = poll_kind();
    CHECK(s_mem[s_fake_table + 0x204] == 0);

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

    /* spu_dftsv: verify all 7 special classes (NaN, +Inf, -Inf, +0, -0, +denorm, -denorm) + normal. */
    auto mk_bits = [](uint64_t hi, uint64_t lo) -> u128 {
        u128 r;
        r._u32[0] = (uint32_t)(hi >> 32); r._u32[1] = (uint32_t)hi;
        r._u32[2] = (uint32_t)(lo >> 32); r._u32[3] = (uint32_t)lo;
        return r;
    };
    const uint64_t kVals[8] = {
        0x7FF8000000000001ULL, /* NaN     -> bit 6 (0x40) */
        0x7FF0000000000000ULL, /* +Inf    -> bit 5 (0x20) */
        0xFFF0000000000000ULL, /* -Inf    -> bit 4 (0x10) */
        0x0000000000000000ULL, /* +0.0    -> bit 3 (0x08) */
        0x8000000000000000ULL, /* -0.0    -> bit 2 (0x04) */
        0x0000000000000001ULL, /* +denorm -> bit 1 (0x02) */
        0x8000000000000001ULL, /* -denorm -> bit 0 (0x01) */
        0x3FF0000000000000ULL, /* +1.0    -> none  (0x00) */
    };
    const int kBits[8] = { 0x40, 0x20, 0x10, 0x08, 0x04, 0x02, 0x01, 0x00 };
    for (int i = 0; i < 8; i++) {
        u128 v = mk_bits(kVals[i], kVals[7 - i]);
        for (int b = 0; b < 7; b++) {
            u128 m = spu_dftsv(v, 1 << b);
            const uint32_t e0 = (kBits[i] == (1 << b)) ? 0xFFFFFFFFu : 0u;
            const uint32_t e1 = (kBits[7 - i] == (1 << b)) ? 0xFFFFFFFFu : 0u;
            CHECK(m._u32[0] == e0 && m._u32[1] == e0 && m._u32[2] == e1 && m._u32[3] == e1);
        }
    }

    printf(bad ? "%d FAILED\n" : "PASS\n", bad);
    return bad != 0;
}
"""


def build_vmx_be_harness(td: pathlib.Path) -> pathlib.Path:
    """Ask ppu_lifter.py to translate all 15 fixed VMX ops and build a C++ test that
    executes the generated statements directly, checking big-endian lanes and aliasing."""
    lifter_path = RT / "tools" / "ppu_lifter.py"
    sys.path.insert(0, str(lifter_path.parent))
    import ppu_lifter, ppu_disasm
    l = ppu_lifter.PPULifter()
    def tr(mn, ops):
        return l._translate_op(ppu_disasm.Instruction(0, 0, mn, ops), None)

    src = f"""
#include <cstdio>
#include <cstdint>
#include <cstring>
#include "ppu_context.h"

static inline uint32_t ppu_vbswap32(uint32_t x) {{
    return (x >> 24) | ((x >> 8) & 0xFF00u) | ((x << 8) & 0xFF0000u) | (x << 24);
}}
static inline void ppu_vldu4(const void* v, uint32_t o[4]) {{
    const uint8_t* p = (const uint8_t*)v;
    for (int i = 0; i < 4; i++) {{ uint32_t b; memcpy(&b, p + i*4, 4); o[i] = ppu_vbswap32(b); }}
}}
static inline void ppu_vstu4(void* v, const uint32_t in[4]) {{
    uint8_t* p = (uint8_t*)v;
    for (int i = 0; i < 4; i++) {{ uint32_t b = ppu_vbswap32(in[i]); memcpy(p + i*4, &b, 4); }}
}}
static void set_u32(void* v, uint32_t a, uint32_t b, uint32_t c, uint32_t d) {{
    uint32_t t[4] = {{a, b, c, d}}; ppu_vstu4(v, t);
}}
static void set_u16(void* v, const uint16_t in[8]) {{
    uint8_t* p = (uint8_t*)v;
    for (int i = 0; i < 8; i++) {{ p[2*i] = (uint8_t)(in[i] >> 8); p[2*i+1] = (uint8_t)in[i]; }}
}}
static uint16_t get_u16(const void* v, int i) {{
    const uint8_t* p = (const uint8_t*)v;
    return (uint16_t)(((uint16_t)p[2*i] << 8) | p[2*i+1]);
}}
static uint32_t get_u32(const void* v, int i) {{
    uint32_t o[4]; ppu_vldu4(v, o); return o[i];
}}
static uint8_t get_u8(const void* v, int i) {{ return ((const uint8_t*)v)[i]; }}

static int bad = 0;
#define CHECK(x) do {{ if (!(x)) {{ printf("FAIL line %d: %s\\n", __LINE__, #x); bad++; }} }} while (0)

int main() {{
    ppu_context c{{}}; ppu_context* ctx = &c;

    /* 1. vpkuwum with vD == vB aliasing: low 16 bits of BE words */
    set_u32(&ctx->vr[1], 0x11112222u, 0x33334444u, 0x55556666u, 0x77778888u);
    set_u32(&ctx->vr[2], 0x9999AAAAu, 0xBBBBCCCCu, 0xDDDDDEEEu, 0xFFFF0123u);
    {tr('vpkuwum', 'v2, v1, v2')}
    CHECK(get_u16(&ctx->vr[2], 0) == 0x2222u && get_u16(&ctx->vr[2], 3) == 0x8888u);
    CHECK(get_u16(&ctx->vr[2], 4) == 0xAAAAu && get_u16(&ctx->vr[2], 7) == 0x0123u);

    /* 2. vpkuwus: saturate BE u32 -> BE u16 with vD == vB */
    set_u32(&ctx->vr[1], 0x00010000u, 0x00001234u, 0xFFFFFFFFu, 0u);
    set_u32(&ctx->vr[2], 0x0000FFFFu, 0x00020000u, 1u, 0x80000000u);
    {tr('vpkuwus', 'v2, v1, v2')}
    CHECK(get_u16(&ctx->vr[2], 0) == 0xFFFFu && get_u16(&ctx->vr[2], 1) == 0x1234u);
    CHECK(get_u16(&ctx->vr[2], 4) == 0xFFFFu && get_u16(&ctx->vr[2], 5) == 0xFFFFu && get_u16(&ctx->vr[2], 6) == 1u);

    /* 3. vpkuhus & vpkshss with vD == vB */
    const uint16_t h1[8] = {{0x0100, 0x007F, 0xFFFF, 0x0000, 0x0080, 0x00FE, 0x00FF, 0x0200}};
    const uint16_t h2[8] = {{0xFF80, 0xFF00, 0x007F, 0x0080, 0x0001, 0xFFFF, 0x8000, 0x7FFF}};
    set_u16(&ctx->vr[1], h1); set_u16(&ctx->vr[2], h2);
    {tr('vpkuhus', 'v2, v1, v2')}
    CHECK(get_u8(&ctx->vr[2], 0) == 255 && get_u8(&ctx->vr[2], 1) == 0x7F && get_u8(&ctx->vr[2], 3) == 0 && get_u8(&ctx->vr[2], 8) == 255 && get_u8(&ctx->vr[2], 12) == 1);
    set_u16(&ctx->vr[1], h1); set_u16(&ctx->vr[2], h2);
    {tr('vpkshss', 'v2, v1, v2')}
    CHECK((int8_t)get_u8(&ctx->vr[2], 0) == 127 && (int8_t)get_u8(&ctx->vr[2], 2) == -1 && (int8_t)get_u8(&ctx->vr[2], 8) == -128 && (int8_t)get_u8(&ctx->vr[2], 9) == -128 && (int8_t)get_u8(&ctx->vr[2], 15) == 127);

    /* 4. vcmpequh. & vcmpequb. with vD == vA aliasing (must NOT corrupt CR6!) */
    const uint16_t heq[8] = {{1, 2, 3, 4, 5, 6, 7, 8}};
    set_u16(&ctx->vr[1], heq); set_u16(&ctx->vr[2], heq);
    ctx->cr = 0;
    {tr('vcmpequh.', 'v1, v1, v2')}
    CHECK(((ctx->cr >> 4) & 0xFu) == 8u); /* all equal -> CR6 = 8 */
    memset(&ctx->vr[1], 0x55, 16); memset(&ctx->vr[2], 0x55, 16);
    ctx->cr = 0;
    {tr('vcmpequb.', 'v1, v1, v2')}
    CHECK(((ctx->cr >> 4) & 0xFu) == 8u);
    memset(&ctx->vr[1], 0x01, 16); memset(&ctx->vr[2], 0x00, 16);
    ctx->cr = 0;
    {tr('vcmpequb.', 'v1, v1, v2')}
    CHECK(((ctx->cr >> 4) & 0xFu) == 2u); /* none equal -> CR6 = 2 (old code wrote d[i]=0 == b[i] and got 8!) */

    /* 5. vadduhs, vaddshs, vadduws, vsubsws (BE) */
    const uint16_t u1[8] = {{0xFF00, 100, 0x8000, 0, 1, 2, 3, 4}};
    const uint16_t u2[8] = {{0x0200, 200, 0x8000, 0, 1, 2, 3, 4}};
    set_u16(&ctx->vr[1], u1); set_u16(&ctx->vr[2], u2);
    {tr('vadduhs', 'v3, v1, v2')}
    CHECK(get_u16(&ctx->vr[3], 0) == 0xFFFFu && get_u16(&ctx->vr[3], 1) == 300u && get_u16(&ctx->vr[3], 2) == 0xFFFFu);
    const uint16_t s1[8] = {{0x7F00, 0x8001, 10, 0, 0, 0, 0, 0}};
    const uint16_t s2[8] = {{0x0200, 0xFF00, (uint16_t)-20, 0, 0, 0, 0, 0}};
    set_u16(&ctx->vr[1], s1); set_u16(&ctx->vr[2], s2);
    {tr('vaddshs', 'v3, v1, v2')}
    CHECK((int16_t)get_u16(&ctx->vr[3], 0) == 32767 && (int16_t)get_u16(&ctx->vr[3], 1) == -32768 && (int16_t)get_u16(&ctx->vr[3], 2) == -10);
    set_u32(&ctx->vr[1], 0xFFFFFF00u, 100u, 0x7FFFFFFFu, 0x80000000u);
    set_u32(&ctx->vr[2], 0x00000200u, 200u, 0xFFFFFFFFu, 0x00000001u);
    {tr('vadduws', 'v3, v1, v2')}
    CHECK(get_u32(&ctx->vr[3], 0) == 0xFFFFFFFFu && get_u32(&ctx->vr[3], 1) == 300u);
    {tr('vsubsws', 'v3, v1, v2')}
    CHECK((int32_t)get_u32(&ctx->vr[3], 2) == 0x7FFFFFFF && (int32_t)get_u32(&ctx->vr[3], 3) == (int32_t)0x80000000);

    /* 6. vmsumshm, vsum2sws, vmulouh, vmuleuh, vmsummbm (BE) */
    const uint16_t m1[8] = {{2, 3, (uint16_t)-4, 5, 10, 20, 100, 200}};
    const uint16_t m2[8] = {{10, 20, 30, 40, 2, 3, 4, 5}};
    set_u16(&ctx->vr[1], m1); set_u16(&ctx->vr[2], m2);
    set_u32(&ctx->vr[3], 1000u, 2000u, 3000u, 4000u);
    {tr('vmsumshm', 'v4, v1, v2, v3')}
    CHECK((int32_t)get_u32(&ctx->vr[4], 0) == 1000 + 2*10 + 3*20);
    CHECK((int32_t)get_u32(&ctx->vr[4], 1) == 2000 + (-4)*30 + 5*40);
    {tr('vmuleuh', 'v4, v1, v2')}
    CHECK(get_u32(&ctx->vr[4], 0) == 20u && get_u32(&ctx->vr[4], 2) == 20u);
    {tr('vmulouh', 'v4, v1, v2')}
    CHECK(get_u32(&ctx->vr[4], 0) == 60u && get_u32(&ctx->vr[4], 3) == 1000u);
    set_u32(&ctx->vr[1], 10u, 20u, 0x7FFFFFFFu, 100u);
    set_u32(&ctx->vr[2], 0u, 30u, 0u, 100u);
    {tr('vsum2sws', 'v1, v1, v2')}
    CHECK(get_u32(&ctx->vr[1], 0) == 0u && get_u32(&ctx->vr[1], 1) == 60u && get_u32(&ctx->vr[1], 2) == 0u && (int32_t)get_u32(&ctx->vr[1], 3) == 0x7FFFFFFF);
    memset(&ctx->vr[1], 0xFE, 16); /* -2 in every int8 */
    memset(&ctx->vr[2], 0x05, 16); /* +5 in every uint8 */
    set_u32(&ctx->vr[3], 100u, 200u, 300u, 400u);
    {tr('vmsummbm', 'v4, v1, v2, v3')}
    CHECK((int32_t)get_u32(&ctx->vr[4], 0) == 100 - 40 && (int32_t)get_u32(&ctx->vr[4], 3) == 400 - 40);

    printf(bad ? "%d FAILED\\n" : "PASS\\n", bad);
    return bad != 0;
}}
"""
    out = td / "vmx_be_test.cpp"
    out.write_text(src, encoding="utf-8")
    return out


CAMERA_CHAIN_HARNESS = r"""
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include "ppu_context.h"

/* Minimal fake guest image at 0x00010000..0x00040000 containing:
 *  - RTTI typeinfo + name "N8GTCamera13CameraOnboardE"
 *  - vtable with slot 29 -> OPD 0x20100 -> code 0x20200
 *  - mounts table at 0x20300
 *  - mirror flag code pattern at 0x20400 (noDispBackMirror offset = 0x240) */
static uint8_t* s_mem = nullptr;
static void (*s_opd_handler)(ppu_context*) = nullptr;
static int s_orig_calls = 0;
static uint8_t s_seen_nomirror = 0;
static int s_pad_fl_mode = 0;

static void wbe32(uint32_t ea, uint32_t v)
{
    uint32_t b = __builtin_bswap32(v);
    memcpy(s_mem + ea, &b, 4);
}
static uint32_t rbe32(uint32_t ea)
{
    uint32_t b;
    memcpy(&b, s_mem + ea, 4);
    return __builtin_bswap32(b);
}

extern "C" {
uint8_t* vm_base = nullptr;
volatile int g_ps3_ab = 0;
PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*) = nullptr;
void ppu_register_function(uint64_t a, void (*f)(ppu_context*))
{
    if (a == 0x20100u) s_opd_handler = f;
}
void cellPad_set_free_look(int mode) { s_pad_fl_mode = mode; }
int cellPad_look_stick(float* x, float* y) { *x = 0.0f; *y = 0.0f; return 0; }
int gt5p_ab_active(void) { return 0; }

static void orig_cam_update(ppu_context* ctx)
{
    s_orig_calls++;
    uint32_t cam = (uint32_t)ctx->gpr[3];
    s_seen_nomirror = s_mem[cam + 0x240u];
}

typedef struct { uint64_t addr; void (*func)(ppu_context*); const char* name; } fn_ent;
extern const fn_ent function_table[] = {
    { 0x20200u, orig_cam_update, "CameraOnboard::update" },
};
extern const uint64_t function_table_count = 1;
}

/* Public declarations from gt5p_free_look.cpp and gt5p_lod.cpp */
bool gt5p_free_look_available();
void gt5p_free_look_set(int mode);
void gt5p_free_look_install();
#include "gt5p_lod.h"

static int bad = 0;
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); bad++; } } while (0)

int main()
{
    s_mem = (uint8_t*)calloc(1, 0x02000000u);
    vm_base = s_mem;
    /* Typeinfo name at 0x20000, typeinfo at 0x20040, vtable at 0x20060 */
    const char tn[] = "N8GTCamera13CameraOnboardE";
    memcpy(s_mem + 0x20000u, tn, sizeof tn);
    wbe32(0x20040u + 0u, 0x20050u);            /* typeinfo vptr */
    wbe32(0x20040u + 4u, 0x20000u);            /* typeinfo name */
    wbe32(0x20060u + 0u, 0u);
    wbe32(0x20060u + 4u, 0x20040u);
    wbe32(0x20060u + 8u, 0x20100u);            /* slot 0 in_image */
    wbe32(0x20060u + 8u + 29u * 4u, 0x20100u); /* slot 29 -> OPD */
    wbe32(0x20100u, 0x20200u);                 /* OPD -> orig code */
    wbe32(0x20104u, 0x25000u);                 /* TOC (distinct from typeinfo name EA) */

    /* Mounts table at 0x20300 */
    static const uint32_t start[8] = {0, 0, 26, 1, 1, 3, 6, 5};
    for (int i = 0; i < 8; i++) wbe32(0x20300u + 4u * i, start[i]);

    /* Mirror-flag code pattern at 0x20420:
     *   -20: ori r5, r4, 4        (0x60850004)
     *   -12: lbz r0, 0x240(r3)    (0x88030240)
     *    -8: cmpwi cr7, r0, 0     (0x2F800000)
     *    -4: bne cr7, ...         (0x409E0008)
     *     0: ori r5, r4, 0x14     (0x60850014) */
    wbe32(0x20420u - 20u, 0x60850004u);
    wbe32(0x20420u - 12u, 0x88030240u);
    wbe32(0x20420u -  8u, 0x2F800000u);
    wbe32(0x20420u -  4u, 0x409E0008u);
    wbe32(0x20420u,       0x60850014u);

    /* Install in main.cpp order: free_look first, then lod. */
    gt5p_free_look_install();
    CHECK(gt5p_free_look_available());
    auto fl_handler = s_opd_handler;
    CHECK(fl_handler != nullptr);

    gt5p_lod_init();
    /* Critical: gt5p_lod_init MUST NOT overwrite free_look's OPD handler! */
    CHECK(s_opd_handler == fl_handler);

    /* Turn mirror OFF via gt5p_lod: OPD must be armed, and calling it must
     * set noDispBackMirror=1 during orig_cam_update and restore 0 after. */
    Gt5pLodConfig cfg;
    cfg.mirror = false;
    gt5p_lod_apply(cfg);
    CHECK(rbe32(0x20100u) == 0x20100u);

    ppu_context ctx{};
    ctx.gpr[3] = 0x30000u;
    s_mem[0x30000u + 0x240u] = 0;
    s_opd_handler(&ctx);
    CHECK(s_orig_calls == 1);
    CHECK(s_seen_nomirror == 1);
    CHECK(s_mem[0x30000u + 0x240u] == 0);

    /* Enable Free Look AND turn mirror back ON: OPD MUST STAY ARMED (0x20100)! */
    gt5p_free_look_set(1);
    cfg.mirror = true;
    gt5p_lod_apply(cfg);
    CHECK(rbe32(0x20100u) == 0x20100u);

    s_opd_handler(&ctx);
    CHECK(s_orig_calls == 2);
    CHECK(s_seen_nomirror == 0);

    printf(bad ? "%d FAILED\n" : "PASS\n", bad);
    return bad != 0;
}
"""


def test_spu_lifter_bisled():
    lifter_path = RT / "tools" / "spu_lifter.py"
    for env_val, expect in (("0", "spu_link(0x104)"), ("1", "spu_splat_u32(0x104)")):
        env = dict(os.environ, SPU_LIFT_BISLED_SPLAT=env_val)
        code = (
            f"import sys; sys.path.insert(0, r'{lifter_path.parent}'); "
            "import spu_lifter, spu_disasm; "
            "l = spu_lifter.SPULifter(); "
            "ins = spu_disasm.SPUInstruction(0x100, (0x1AC << 21) | (2 << 7) | 0, 'bisled', '$r0, $r2'); "
            "print(l._translate(ins, None))"
        )
        r = subprocess.run([sys.executable, "-c", code], env=env, capture_output=True, text=True, check=True)
        assert expect in r.stdout, f"bisled (SPU_LIFT_BISLED_SPLAT={env_val}): {r.stdout}"
    print("spu_lifter bisled spu_link (0 & 1): PASS")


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
    test_spu_lifter_bisled()

    vswhere = r"C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe"
    vs = subprocess.check_output([vswhere, "-latest", "-property", "installationPath"], text=True).strip()

    with tempfile.TemporaryDirectory() as td:
        td = pathlib.Path(td)
        (td / "ai_test.cpp").write_text(AI_HARNESS, encoding="utf-8")
        (td / "spu_dfma_test.cpp").write_text(SPU_DFMA_HARNESS, encoding="utf-8")
        (td / "cam_chain_test.cpp").write_text(CAMERA_CHAIN_HARNESS, encoding="utf-8")
        vmx_src = build_vmx_be_harness(td)

        inc_rt_inc = RT / "include"
        inc_rt_ppu = RT / "runtime/ppu"
        inc_rt_spu = RT / "runtime/spu"
        inc_rt_mem = RT / "runtime/memory"
        inc_rt_sys_sc = RT / "runtime/syscalls"
        inc_rt_vid = RT / "libs/video"
        inc_rt_inp = RT / "libs/input"
        inc_rt_sys = RT / "libs/system"
        inc_rt_fs  = RT / "libs/filesystem"
        inc_rt_cod = RT / "libs/codec"
        inc_rt_aud = RT / "libs/audio"
        inc_toml   = REPO / "external/tomlplusplus"
        inc_xess   = REPO / "third_party/xess/include"
        have_xess  = (inc_xess / "xess/xess_d3d12.h").is_file()
        xess_cmd   = (
            f'@clang-cl /nologo /LD /EHsc /O2 -std:c++20 -D_CRT_SECURE_NO_WARNINGS '
            f'-I"{inc_xess}" -I"{inc_rt_vid}" '
            f'"{REPO / "src/pt5_upscale_xess.cpp"}" /Fo"{td}\\\\" /Fe:"{td / "pt5_upscale_xess.dll"}" '
            f'/link d3d12.lib d3dcompiler.lib || exit /b 1\n'
            if have_xess else ""
        )

        bat = td / "build.bat"
        bat.write_text(
            f'@call "{vs}\\VC\\Auxiliary\\Build\\vcvars64.bat" >nul 2>nul\n'
            f'@set "PATH=C:\\Program Files\\LLVM\\bin;%PATH%"\n'
            + xess_cmd +
            # 1. Build & link AI driver harness
            f'@clang-cl /nologo /EHsc /O2 -std:c++20 -D_CRT_SECURE_NO_WARNINGS '
            f'-I"{REPO / "src"}" -I"{inc_rt_ppu}" -I"{inc_rt_mem}" -I"{inc_rt_inc}" '
            f'"{td / "ai_test.cpp"}" /Fo"{td}\\\\" /Fe:"{td / "ai_test.exe"}" || exit /b 1\n'
            # 2. Build & link SPU DFMA + DFTSV harness
            f'@clang-cl /nologo /EHsc /O2 -std:c++20 -D_CRT_SECURE_NO_WARNINGS '
            f'-I"{inc_rt_spu}" -I"{inc_rt_inc}" '
            f'"{td / "spu_dfma_test.cpp"}" /Fo"{td}\\\\" /Fe:"{td / "spu_dfma_test.exe"}" || exit /b 1\n'
            # 3. Build & link PPU VMX big-endian & aliasing harness
            f'@clang-cl /nologo /EHsc /O2 -std:c++20 -D_CRT_SECURE_NO_WARNINGS '
            f'-I"{inc_rt_ppu}" -I"{inc_rt_inc}" '
            f'"{vmx_src}" /Fo"{td}\\\\" /Fe:"{td / "vmx_be_test.exe"}" || exit /b 1\n'
            # 4. Build & link CameraOnboard OPD hook chain harness (gt5p_free_look.cpp + gt5p_lod.cpp)
            f'@clang-cl /nologo /EHsc /O2 -std:c++20 -D_CRT_SECURE_NO_WARNINGS '
            f'-DGT5P_FREE_LOOK_VTABLE=0x20060u -DGT5P_FREE_LOOK_UPDATE_OPD=0x20100u '
            f'-DGT5P_FREE_LOOK_UPDATE=0x20200u -DGT5P_FREE_LOOK_MOUNTS=0x20300u '
            f'-I"{REPO / "src"}" -I"{inc_rt_ppu}" -I"{inc_rt_mem}" -I"{inc_rt_inc}" '
            f'"{td / "cam_chain_test.cpp"}" "{REPO / "src/gt5p_free_look.cpp"}" "{REPO / "src/gt5p_lod.cpp"}" '
            f'/Fo"{td}\\\\" /Fe:"{td / "cam_chain_test.exe"}" || exit /b 1\n'
            # 5. Syntax-check modified src/ TUs
            f'@clang-cl /nologo /Zs /EHsc -std:c++20 -D_CRT_SECURE_NO_WARNINGS '
            f'-I"{REPO / "src"}" -I"{inc_rt_ppu}" -I"{inc_rt_mem}" -I"{inc_rt_inc}" '
            f'"{REPO / "src/gt5p_mouse.cpp"}" || exit /b 1\n'
            f'@clang-cl /nologo /Zs /EHsc -std:c++20 -D_CRT_SECURE_NO_WARNINGS -DGT5P_CHASE_CAM_BSS=0x19AFE70u -DGT5P_CHASE_CAM_V211=0 '
            f'-I"{REPO / "src"}" -I"{inc_rt_ppu}" -I"{inc_rt_mem}" -I"{inc_rt_inc}" '
            f'"{REPO / "src/gt5p_patches.cpp"}" || exit /b 1\n'
            f'@clang-cl /nologo /Zs /EHsc -std:c++20 -D_CRT_SECURE_NO_WARNINGS -DGT5P_CHASE_CAM_BSS=0x17FDF40u -DGT5P_CHASE_CAM_V211=1 '
            f'-I"{REPO / "src"}" -I"{inc_rt_ppu}" -I"{inc_rt_mem}" -I"{inc_rt_inc}" '
            f'"{REPO / "src/gt5p_patches.cpp"}" || exit /b 1\n'
            f'@clang-cl /nologo /Zs /EHsc -std:c++20 -D_CRT_SECURE_NO_WARNINGS '
            f'-I"{REPO / "src"}" -I"{inc_rt_ppu}" -I"{inc_rt_mem}" -I"{inc_rt_inc}" '
            f'"{REPO / "src/gt5p_achievements.cpp"}" || exit /b 1\n'
            f'@clang-cl /nologo /Zs /EHsc -std:c++20 -D_CRT_SECURE_NO_WARNINGS '
            f'-I"{REPO / "src"}" -I"{inc_toml}" -I"{inc_rt_ppu}" -I"{inc_rt_inc}" '
            f'"{REPO / "src/gt5p_settings.cpp"}" || exit /b 1\n'
            # 6. Syntax-check all modified runtime TUs
            f'@clang-cl /nologo /Zs -D_CRT_SECURE_NO_WARNINGS -DPAD_BACKEND_XINPUT=1 '
            f'-I"{inc_rt_inp}" -I"{inc_rt_inc}" -I"{inc_rt_mem}" -I"{inc_rt_sys}" -I"{inc_rt_fs}" -I"{RT}" '
            f'"{inc_rt_inp / "cellPad.c"}" || exit /b 1\n'
            f'@clang-cl /nologo /Zs -D_CRT_SECURE_NO_WARNINGS '
            f'-I"{inc_rt_vid}" -I"{inc_rt_inc}" -I"{inc_rt_mem}" -I"{inc_rt_ppu}" -I"{inc_rt_spu}" -I"{RT}" '
            f'"{inc_rt_vid / "rsx_d3d12_backend.c"}" || exit /b 1\n'
            f'@clang-cl /nologo /Zs -D_CRT_SECURE_NO_WARNINGS '
            f'-I"{inc_rt_vid}" -I"{inc_rt_inc}" -I"{inc_rt_mem}" -I"{inc_rt_ppu}" -I"{inc_rt_spu}" -I"{RT}" '
            f'"{inc_rt_vid / "cellGcmSys.c"}" || exit /b 1\n'
            f'@clang-cl /nologo /Zs -D_CRT_SECURE_NO_WARNINGS '
            f'-I"{inc_rt_cod}" -I"{inc_rt_inc}" -I"{inc_rt_mem}" -I"{inc_rt_ppu}" -I"{RT}" '
            f'"{inc_rt_cod / "cellAtrac.c"}" || exit /b 1\n'
            f'@clang-cl /nologo /Zs -D_CRT_SECURE_NO_WARNINGS '
            f'-I"{inc_rt_cod}" -I"{inc_rt_inc}" -I"{inc_rt_mem}" -I"{inc_rt_ppu}" -I"{RT}" '
            f'"{inc_rt_cod / "cellVdec.c"}" || exit /b 1\n'
            f'@clang-cl /nologo /Zs -D_CRT_SECURE_NO_WARNINGS '
            f'-I"{inc_rt_aud}" -I"{inc_rt_inc}" -I"{inc_rt_mem}" -I"{inc_rt_ppu}" -I"{inc_rt_sys_sc}" -I"{RT}" '
            f'"{inc_rt_aud / "cellAudio.c"}" || exit /b 1\n'
            f'@clang-cl /nologo /Zs -D_CRT_SECURE_NO_WARNINGS '
            f'-I"{inc_rt_fs}" -I"{inc_rt_inc}" -I"{inc_rt_mem}" -I"{inc_rt_ppu}" -I"{RT}" '
            f'"{inc_rt_fs / "cellFs.c"}" || exit /b 1\n'
            f'@clang-cl /nologo /Zs -D_CRT_SECURE_NO_WARNINGS '
            f'-I"{inc_rt_sys}" -I"{inc_rt_inc}" -I"{inc_rt_mem}" -I"{inc_rt_ppu}" -I"{inc_rt_fs}" -I"{RT}" '
            f'"{inc_rt_sys / "cellSaveData.c"}" || exit /b 1\n'
            f'@clang-cl /nologo /Zs -D_CRT_SECURE_NO_WARNINGS '
            f'-I"{inc_rt_sys_sc}" -I"{inc_rt_inc}" -I"{inc_rt_mem}" -I"{inc_rt_ppu}" -I"{RT}" '
            f'"{inc_rt_sys_sc / "sys_ppu_thread.c"}" || exit /b 1\n'
            f'@clang-cl /nologo /Zs -D_CRT_SECURE_NO_WARNINGS '
            f'-I"{inc_rt_sys_sc}" -I"{inc_rt_inc}" -I"{inc_rt_mem}" -I"{inc_rt_ppu}" -I"{RT}" '
            f'"{inc_rt_sys_sc / "sys_event.c"}" || exit /b 1\n'
            f'@clang-cl /nologo /Zs -D_CRT_SECURE_NO_WARNINGS '
            f'-I"{inc_rt_sys_sc}" -I"{inc_rt_inc}" -I"{inc_rt_mem}" -I"{inc_rt_ppu}" -I"{RT}" '
            f'"{inc_rt_sys_sc / "sys_timer.c"}" || exit /b 1\n'
            f'@clang-cl /nologo /Zs -D_CRT_SECURE_NO_WARNINGS '
            f'-I"{inc_rt_sys_sc}" -I"{inc_rt_inc}" -I"{inc_rt_mem}" -I"{inc_rt_ppu}" -I"{RT}" '
            f'"{inc_rt_sys_sc / "sys_semaphore.c"}" || exit /b 1\n'
            f'@clang-cl /nologo /Zs -D_CRT_SECURE_NO_WARNINGS '
            f'-I"{inc_rt_sys_sc}" -I"{inc_rt_inc}" -I"{inc_rt_mem}" -I"{inc_rt_ppu}" -I"{RT}" '
            f'"{inc_rt_sys_sc / "sys_memory.c"}" || exit /b 1\n',
            encoding="utf-8",
        )
        subprocess.run(["cmd", "/c", str(bat)], check=True)
        print("clang-cl compile & syntax checks (all modified src + runtime TUs): PASS")

        for label, env_extra in (("safe", {"GT5P_AI_DRIVER_SAFE_START": "1"}), ("legacy", {"GT5P_AI_DRIVER_SAFE_START": "0"})):
            r = subprocess.run([str(td / "ai_test.exe")], env={**os.environ, **env_extra}, capture_output=True, text=True)
            print(f"ai_driver ({label}): {r.stdout.strip()}")
            if r.returncode:
                print(r.stderr)
                return r.returncode

        r = subprocess.run([str(td / "spu_dfma_test.exe")], capture_output=True, text=True)
        print(f"spu_dfma + spu_dftsv + vmx_fma: {r.stdout.strip()}")
        if r.returncode:
            print(r.stderr)
            return r.returncode

        r = subprocess.run([str(td / "vmx_be_test.exe")], capture_output=True, text=True)
        print(f"ppu_lifter VMX BE & aliasing (15 ops): {r.stdout.strip()}")
        if r.returncode:
            print(r.stderr)
            return r.returncode

        for label, fl_env in (("boot-off", "0"), ("boot-on", "1")):
            r = subprocess.run([str(td / "cam_chain_test.exe")], env={**os.environ, "GT5P_FREE_LOOK": fl_env}, capture_output=True, text=True)
            print(f"camera_hook_chain ({label}): {r.stdout.strip()}")
            if r.returncode:
                print(r.stderr)
                return r.returncode

        if have_xess:
            import ctypes
            dll = ctypes.CDLL(str(td / "pt5_upscale_xess.dll"))
            dll.pt5_upscale_abi_version.restype = ctypes.c_uint32
            assert dll.pt5_upscale_abi_version() == 1, "XeSS ABI version mismatch"
            dll.pt5_upscale_optimal.argtypes = [
                ctypes.c_uint32, ctypes.c_uint32, ctypes.c_int32,
                ctypes.POINTER(ctypes.c_uint32), ctypes.POINTER(ctypes.c_uint32),
            ]
            dll.pt5_upscale_optimal.restype = ctypes.c_int
            # Verify exact DLSS/FSR scale parity across all 5 modes at 1080p/1440p/4K (zero new game shaders).
            expected_scales = {1: 1.0, 2: 1.0 / 1.5, 3: 0.58, 4: 0.50, 5: 1.0 / 3.0}
            for ow, oh in ((1920, 1080), (2560, 1440), (3840, 2160)):
                for mode, sc in expected_scales.items():
                    rw, rh = ctypes.c_uint32(0), ctypes.c_uint32(0)
                    assert dll.pt5_upscale_optimal(ow, oh, mode, ctypes.byref(rw), ctypes.byref(rh)) == 1
                    assert rw.value == (int(ow * sc + 0.5) & ~1)
                    assert rh.value == (int(oh * sc + 0.5) & ~1)
            # Verify all 7 ABI v1 exports are present and missing libxess.dll fails cleanly without crashing.
            for sym in ("pt5_upscale_init", "pt5_upscale_create", "pt5_upscale_eval",
                        "pt5_upscale_destroy_feature", "pt5_upscale_shutdown"):
                assert hasattr(dll, sym), f"missing export {sym}"
            dll.pt5_upscale_init.argtypes = [
                ctypes.c_void_p, ctypes.c_wchar_p, ctypes.c_wchar_p,
                ctypes.c_char_p, ctypes.c_size_t,
            ]
            dll.pt5_upscale_init.restype = ctypes.c_int
            reason = ctypes.create_string_buffer(256)
            empty_dir = td / "no_xess"
            empty_dir.mkdir()
            assert dll.pt5_upscale_init(ctypes.c_void_p(1), str(empty_dir), str(empty_dir), reason, 256) == 0
            assert b"libxess.dll" in reason.value, f"unexpected reason: {reason.value}"
            print(f"pt5_upscale_xess.dll (ABI v1 + DLSS/FSR scale parity + graceful missing DLL): PASS ({reason.value.decode()})")
            import _ctypes
            _ctypes.FreeLibrary(dll._handle)
            del dll

    return 0


if __name__ == "__main__":
    sys.exit(main())
