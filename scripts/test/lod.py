"""Unit + compile test for src/gt5p_lod.cpp and F1 UI / settings wiring.

Compiles src/gt5p_lod.cpp against a synthetic guest VM image with mock RTTI,
vtables, OPDs, and PPC code patterns, and exercises:
  1. Discovery of all 4 car render OPDs, T/K, small_factor, and env thunk/lod_off
  2. Default config leaves every OPD unarmed
  3. car_detail=50 scales K/T/small_factor around car_render and restores
  4. track_detail=50 scales lod/lodEnv around env_push and car_render cancels it
  5. simplest_models=true sets/restores forceRoughestLOD
  6. car_shadows=false / car_reflections=false skip shadow/reflect calls
  7. shadow_dist=50 & shadow_cascades=1 scale/cap all 3 shadow blocks and restore
  8. Resetting to defaults unarms all OPDs back to original code pointers
Also syntax/compile-checks src/gt5p_settings.cpp and src/gt5p_settings_ui.cpp.
"""
import os
import pathlib
import subprocess
import tempfile

REPO = pathlib.Path(__file__).resolve().parents[2]
RT = pathlib.Path(os.environ.get("PS3RECOMP_DIR") or REPO / "scratch" / "runtime")
if not RT.exists():
    RT = REPO.parent / "ps3recomp-tourline5"

HARNESS = r"""
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <unordered_map>
#include <vector>

#include "ppu_context.h"
#include "gt5p_lod.h"

extern "C" {
uint8_t* vm_base = nullptr;
typedef struct { uint64_t addr; void (*func)(ppu_context*); const char* name; } func_entry;
PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*) = nullptr;
}

extern "C" volatile int g_ps3_ab = -1;             /* no GT5P_AB test */
void gt5p_free_look_need_camera(bool) {}
bool gt5p_free_look_chain_camera(uint32_t, bool (*)(uint32_t), void (*)(uint32_t, bool), uint32_t*) { return false; }
static std::unordered_map<uint64_t, void (*)(ppu_context*)> g_reg;
extern "C" void ppu_register_function(uint64_t addr, void (*fn)(ppu_context*)) {
    g_reg[addr] = fn;
}

static void wr32(uint32_t ea, uint32_t v) {
    uint8_t* p = vm_base + ea;
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);  p[3] = (uint8_t)(v);
}
static uint32_t rd32(uint32_t ea) {
    const uint8_t* p = vm_base + ea;
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}
static void wrf(uint32_t ea, float f) { uint32_t u; memcpy(&u, &f, 4); wr32(ea, u); }
static float rdf(uint32_t ea) { uint32_t u = rd32(ea); float f; memcpy(&f, &u, 4); return f; }

/* Synthetic guest layout inside 0x00010000..0x02000000 */
static constexpr uint32_t kT_EA     = 0x01800010u;
static constexpr uint32_t kK_EA     = 0x01800014u;
static constexpr uint32_t kSmall_EA = 0x01800024u;
static constexpr uint32_t kLodOff   = 0x16D8u;

static constexpr uint32_t kCodeNormal  = 0x00020000u;
static constexpr uint32_t kCodeWheels  = 0x00020100u;
static constexpr uint32_t kCodeShadow  = 0x00020200u;
static constexpr uint32_t kCodeReflect = 0x00020300u;
static constexpr uint32_t kCodeSmall   = 0x00020400u;
static constexpr uint32_t kCodeTPick   = 0x00020500u;
static constexpr uint32_t kCodeKPick   = 0x00020600u;
static constexpr uint32_t kCodeEnvThk  = 0x00020700u;
static constexpr uint32_t kCodeEnvBody = 0x00020800u;

static constexpr uint32_t kOpdNormal   = 0x00030000u;
static constexpr uint32_t kOpdWheels   = 0x00030008u;
static constexpr uint32_t kOpdShadow   = 0x00030010u;
static constexpr uint32_t kOpdReflect  = 0x00030018u;
static constexpr uint32_t kOpdEnvThk   = 0x00030020u;

static constexpr uint32_t kParamObj    = 0x01900000u; /* whole=kParamObj-0x10 */

/* Observed values during mock guest calls */
static float g_seen_k = 0, g_seen_t = 0, g_seen_small = 0;
static int   g_shadow_calls = 0, g_reflect_calls = 0;
static float g_seen_lod = 0, g_seen_lodenv = 0, g_seen_shfar[3] = {};
static int   g_seen_rough[2] = {}, g_seen_casc[3] = {};

static void mock_normal(ppu_context*) {
    g_seen_k = rdf(kK_EA); g_seen_t = rdf(kT_EA); g_seen_small = rdf(kSmall_EA);
}
static void mock_wheels(ppu_context*) {
    g_seen_k = rdf(kK_EA); g_seen_t = rdf(kT_EA); g_seen_small = rdf(kSmall_EA);
}
static void mock_shadow(ppu_context*)  { g_shadow_calls++; }
static void mock_reflect(ppu_context*) { g_reflect_calls++; }
static void mock_env_body(ppu_context*) {
    g_seen_lod    = rdf(kParamObj + kLodOff);
    g_seen_lodenv = rdf(kParamObj + kLodOff + 0x1Cu);
    g_seen_rough[0] = vm_base[kParamObj + kLodOff + 0x18u];
    g_seen_rough[1] = vm_base[kParamObj + kLodOff + 0x1Cu + 0x18u];
    const uint32_t rel[3] = {0xCCu, 0x88u, 0x44u};
    for (int j = 0; j < 3; j++) {
        uint32_t sh = kParamObj + kLodOff - rel[j];
        g_seen_shfar[j] = rdf(sh + 0x14u);
        g_seen_casc[j]  = (int)rd32(sh + 0x20u);
    }
    /* Emulate GT5 computing K = 100*h / discreteBase */
    wrf(kK_EA, 72000.0f / g_seen_lod);
    wrf(kT_EA, g_seen_lod / 72000.0f);
}

extern "C" {
extern const func_entry function_table[] = {
    {kCodeNormal,  mock_normal,   "normal"},
    {kCodeWheels,  mock_wheels,   "wheels"},
    {kCodeShadow,  mock_shadow,   "shadow"},
    {kCodeReflect, mock_reflect,  "reflect"},
    {kCodeEnvBody, mock_env_body, "env_body"},
    {0, nullptr, nullptr},
};
extern const uint64_t function_table_count = 5;
}

static uint32_t g_str_cur = 0x00040000u;
static uint32_t g_ti_cur  = 0x00050000u;
static uint32_t g_vt_cur  = 0x00060000u;

static uint32_t put_str(const char* s) {
    uint32_t ea = g_str_cur;
    size_t n = strlen(s) + 1;
    memcpy(vm_base + ea, s, n);
    g_str_cur = (ea + (uint32_t)n + 3u) & ~3u;
    return ea;
}
static uint32_t put_ti(const char* name) {
    uint32_t sea = put_str(name);
    uint32_t ti = g_ti_cur; g_ti_cur += 0x40u;
    wr32(ti + 0, 0x00010000u); /* dummy vptr in image */
    wr32(ti + 4, sea);
    return ti;
}
static void put_vtable(uint32_t ti, uint32_t opd) {
    uint32_t vt = g_vt_cur; g_vt_cur += 0x40u;
    wr32(vt + 0, 0);
    wr32(vt + 4, ti);
    wr32(vt + 8, opd);
}
static uint32_t mk_bl(uint32_t from, uint32_t to) {
    return 0x48000001u | (((uint32_t)(to - from)) & 0x03FFFFFCu);
}
static uint32_t mk_b(uint32_t from, uint32_t to) {
    return 0x48000000u | (((uint32_t)(to - from)) & 0x03FFFFFCu);
}

static bool approx(float a, float b) { return std::fabs(a - b) <= std::fabs(b) * 1e-4f + 1e-5f; }

int main() {
    std::vector<uint8_t> mem(0x02100000u, 0);
    vm_base = mem.data();

    /* OPDs */
    wr32(kOpdNormal,  kCodeNormal);
    wr32(kOpdWheels,  kCodeWheels);
    wr32(kOpdShadow,  kCodeShadow);
    wr32(kOpdReflect, kCodeReflect);
    wr32(kOpdEnvThk,  kCodeEnvThk);

    /* Car RTTI + vtables */
    put_vtable(put_ti("N8GTRender11CarGraphics4Impl16CallNormalRenderE"), kOpdNormal);
    put_vtable(put_ti("N8GTRender11CarGraphics4Impl26CallNormalRenderWithWheelsE"), kOpdWheels);
    put_vtable(put_ti("N8GTRender11CarGraphics4Impl16CallShadowRenderE"), kOpdShadow);
    put_vtable(put_ti("N8GTRender11CarGraphics4Impl17CallReflectRenderE"), kOpdReflect);

    /* CallNormalRender calls kCodeSmall */
    wr32(kCodeNormal, mk_bl(kCodeNormal, kCodeSmall));

    /* ABS patterns for T, K, small_factor */
    uint32_t t_hi = (kT_EA + 0x8000u) >> 16, t_lo = kT_EA & 0xFFFFu;
    wr32(kCodeTPick + 0, 0x3D200000u | t_hi);
    wr32(kCodeTPick + 4, 0x38600000u);
    wr32(kCodeTPick + 8, 0xC1A90000u | t_lo);
    wr32(kCodeTPick + 12, 0xFF8D0800u);

    uint32_t k_hi = (kK_EA + 0x8000u) >> 16, k_lo = kK_EA & 0xFFFFu;
    wr32(kCodeKPick + 0, 0x3D200000u | k_hi);
    wr32(kCodeKPick + 4, 0x54A5103Au);
    wr32(kCodeKPick + 8, 0x7C641B78u);
    wr32(kCodeKPick + 12, 0x7CA51670u);
    wr32(kCodeKPick + 16, 0xC1A90000u | k_lo);

    uint32_t s_hi = (kSmall_EA + 0x8000u) >> 16, s_lo = kSmall_EA & 0xFFFFu;
    wr32(kCodeSmall + 0,  0x3D200000u | s_hi);
    wr32(kCodeSmall + 4,  0x38000001u);
    wr32(kCodeSmall + 8,  0xC1AB0000u);
    wr32(kCodeSmall + 12, 0xEC210372u);
    wr32(kCodeSmall + 16, 0xC0090000u | s_lo);
    wr32(kCodeSmall + 20, 0x3D200000u);
    wr32(kCodeSmall + 24, 0xEC210032u);
    wr32(kCodeSmall + 28, 0xC0090000u);
    wr32(kCodeSmall + 32, 0xEC2107F2u);
    wr32(kCodeSmall + 36, 0xFF810000u);

    /* Environment thunk + body -> bl push_fn + push tail */
    static constexpr uint32_t kCodeEnvPush = 0x00020900u;
    wr32(kCodeEnvThk + 0, 0x3863FFFCu); /* addi r3,r3,-4 */
    wr32(kCodeEnvThk + 4, mk_b(kCodeEnvThk + 4, kCodeEnvBody));
    wr32(kCodeEnvBody + 0x00, mk_bl(kCodeEnvBody, kCodeEnvPush));
    wr32(kCodeEnvBody + 0x04, 0x4E800020u);
    wr32(kCodeEnvPush + 0x00, 0x3BFF0000u | kLodOff);         /* addi r31,r31,lod */
    wr32(kCodeEnvPush + 0x04, 0x3BFF0000u | (kLodOff + 0x1Cu)); /* addi r31,r31,lodEnv */
    wr32(kCodeEnvPush + 0x20, 0xC07F0010u);
    wr32(kCodeEnvPush + 0x24, 0xC09F0014u);
    wr32(kCodeEnvPush + 0x28, 0x48000001u);
    wr32(kCodeEnvPush + 0x2C, 0x887F0018u);
    wr32(kCodeEnvPush + 0x30, 0x48000001u);

    /* RTTI for GTCourse::EnvironmentParameterInterface with GlobalEnvironment base at +4 */
    uint32_t ge_ti = put_ti("N8PDIScene17GlobalEnvironmentE");
    uint32_t ep_ti = put_ti("N8GTCourse29EnvironmentParameterInterfaceE");
    wr32(ep_ti + 0xCu, 1);
    wr32(ep_ti + 0x10u, ge_ti);
    wr32(ep_ti + 0x14u, 4u << 8);
    uint32_t sec_vt = g_vt_cur; g_vt_cur += 0x40u;
    wr32(sec_vt + 0, (uint32_t)(-4));
    wr32(sec_vt + 4, ep_ti);
    wr32(sec_vt + 8, 0x00010000u); /* slot 0 */
    wr32(sec_vt + 12, 0x00010000u); /* slot 1 */
    wr32(sec_vt + 16, kOpdEnvThk);  /* slot 2 */

    /* Init parameter object + globals */
    wrf(kT_EA, 10.0f);
    wrf(kK_EA, 200.0f);
    wrf(kSmall_EA, 25.0f);
    wrf(kParamObj + kLodOff, 360.0f);
    wrf(kParamObj + kLodOff + 0x1Cu, 720.0f);
    const uint32_t rel[3] = {0xCCu, 0x88u, 0x44u};
    for (int j = 0; j < 3; j++) {
        uint32_t sh = kParamObj + kLodOff - rel[j];
        wrf(sh + 0x14u, 200.0f);
        wr32(sh + 0x20u, 3u);
    }

    gt5p_lod_init();

    /* 1. Defaults leave all OPDs unarmed */
    assert(rd32(kOpdNormal)  == kCodeNormal);
    assert(rd32(kOpdShadow)  == kCodeShadow);
    assert(rd32(kOpdReflect) == kCodeReflect);
    assert(rd32(kOpdEnvThk)  == kCodeEnvThk);

    /* 2. car_detail=50 scales K*0.5, T*2, small*0.5 and restores */
    Gt5pLodConfig cfg;
    cfg.car_detail = 50;
    gt5p_lod_apply(cfg);
    assert(rd32(kOpdNormal) == kOpdNormal);
    assert(rd32(kOpdEnvThk) == kCodeEnvThk); /* env stays unarmed */
    ppu_context ctx{};
    g_reg[kOpdNormal](&ctx);
    assert(approx(g_seen_k, 100.0f));
    assert(approx(g_seen_t, 20.0f));
    assert(approx(g_seen_small, 12.5f));
    assert(approx(rdf(kK_EA), 200.0f));
    assert(approx(rdf(kT_EA), 10.0f));
    assert(approx(rdf(kSmall_EA), 25.0f));

    /* 3. track_detail=50 + car_detail=100: env scales lod by 2x, car cancels it */
    cfg = Gt5pLodConfig{};
    cfg.track_detail = 50;
    cfg.car_detail = 100;
    gt5p_lod_apply(cfg);
    assert(rd32(kOpdEnvThk) == kOpdEnvThk);
    assert(rd32(kOpdNormal) == kOpdNormal);
    ctx.gpr[3] = (kParamObj - 0x10u) + 4u; /* secondary base at +4 */
    g_reg[kOpdEnvThk](&ctx);
    assert(approx(g_seen_lod, 720.0f));
    assert(approx(g_seen_lodenv, 1440.0f));
    assert(approx(rdf(kParamObj + kLodOff), 360.0f)); /* restored */
    assert(approx(rdf(kK_EA), 100.0f));               /* 72000 / 720 */
    g_reg[kOpdNormal](&ctx);
    assert(approx(g_seen_k, 200.0f));                 /* cancelled 0.5 -> 200! */
    assert(approx(rdf(kK_EA), 100.0f));               /* restored back to track's K */

    /* 4. simplest_models + shadow_dist=50 + shadow_cascades=1 */
    cfg = Gt5pLodConfig{};
    cfg.simplest_models = true;
    cfg.shadow_dist = 50;
    cfg.shadow_cascades = 1;
    gt5p_lod_apply(cfg);
    ctx.gpr[3] = (kParamObj - 0x10u) + 4u;
    g_reg[kOpdEnvThk](&ctx);
    assert(g_seen_rough[0] == 1 && g_seen_rough[1] == 1);
    assert(vm_base[kParamObj + kLodOff + 0x18u] == 0);
    for (int j = 0; j < 3; j++) {
        assert(approx(g_seen_shfar[j], 100.0f));
        assert(g_seen_casc[j] == 1);
        uint32_t sh = kParamObj + kLodOff - rel[j];
        assert(approx(rdf(sh + 0x14u), 200.0f));
        assert(rd32(sh + 0x20u) == 3u);
    }

    /* 5. car_shadows=false & car_reflections=false skip calls */
    cfg = Gt5pLodConfig{};
    cfg.car_shadows = false;
    cfg.car_reflections = false;
    gt5p_lod_apply(cfg);
    g_reg[kOpdShadow](&ctx);
    g_reg[kOpdReflect](&ctx);
    assert(g_shadow_calls == 0 && g_reflect_calls == 0);

    /* 6. Reset to defaults unarms all OPDs */
    gt5p_lod_apply(Gt5pLodConfig{});
    assert(rd32(kOpdNormal)  == kCodeNormal);
    assert(rd32(kOpdShadow)  == kCodeShadow);
    assert(rd32(kOpdReflect) == kCodeReflect);
    assert(rd32(kOpdEnvThk)  == kCodeEnvThk);

    printf("ALL 6 LOD UNIT TESTS PASSED\n");
    return 0;
}
"""

def main():
    vswhere = r"C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe"
    vs = subprocess.check_output([vswhere, "-latest", "-property", "installationPath"], text=True).strip()
    vcvars = os.path.join(vs, r"VC\Auxiliary\Build\vcvars64.bat")
    with tempfile.TemporaryDirectory() as td:
        td = pathlib.Path(td)
        hp = td / "test_lod.cpp"
        hp.write_text(HARNESS, encoding="utf-8")
        exe = td / "test_lod.exe"
        incs = (
            f'-I"{REPO / "src"}" -I"{RT / "libs" / "input"}" -I"{REPO / "external" / "tomlplusplus"}" '
            f'-I"{RT / "include"}" -I"{RT / "runtime" / "ppu"}" '
            f'-I"{RT / "runtime" / "memory"}" -I"{RT / "runtime" / "syscalls"}"'
        )
        bat = td / "run.bat"
        bat.write_text(
            f'@echo off\n'
            f'call "{vcvars}" >nul\n'
            f'set "PATH=C:\\Program Files\\LLVM\\bin;%PATH%"\n'
            f'clang-cl /nologo /EHsc /O2 -std:c++20 -MD /utf-8 -D_CRT_SECURE_NO_WARNINGS '
            f'{incs} "{hp}" "{REPO / "src" / "gt5p_lod.cpp"}" /Fe:"{exe}" || exit /b 1\n'
            f'"{exe}" || exit /b 1\n'
            f'clang-cl /nologo /EHsc /O2 -std:c++20 -MD /utf-8 -D_CRT_SECURE_NO_WARNINGS '
            f'{incs} /c "{REPO / "src" / "gt5p_settings.cpp"}" /Fo:"{td / "s.obj"}" || exit /b 1\n'
            f'clang-cl /nologo /EHsc /O2 -std:c++20 -MD /utf-8 -D_CRT_SECURE_NO_WARNINGS '
            f'{incs} /c "{REPO / "src" / "gt5p_settings_ui.cpp"}" /Fo:"{td / "ui.obj"}" || exit /b 1\n'
            f'echo UI_AND_SETTINGS_COMPILE_OK\n'
        )
        subprocess.run(["cmd", "/c", str(bat)], check=True)

if __name__ == "__main__":
    main()
