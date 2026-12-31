"""Race pipelines made again for changed settings (RSX_PSO_VARIANTS, d3d12/variants.inc), without a graphics card.

    .venv/Scripts/python scripts/test/pso_variants.py [--runtime DIR]

Compiles the real part of the renderer against a small stand-in for the pipeline cache. Random scene pipelines
are "drawn" under one setting, the setting changes, and what the threads then make must be, byte for byte, the
state and the shader text a draw under the new setting asks for. Then the same from the files, in a new process,
with the last one cut off as by a crash; back to the first setting; and members that must be left alone.
"""
import argparse
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts' / 'diag'))
from backend_text import backend_text  # noqa: E402

HEAD = r'''
#define COBJMACROS
#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <d3d12.h>
#include <d3dcompiler.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
typedef uint8_t u8; typedef uint32_t u32; typedef uint64_t u64;
#define PSO_RACE_SEEN 32768
#define PSO_WARM_INPUTS 32
#define RSX_TEX_UNITS 16
static int s_draw_samplers, s_pso_stopping, s_device_lost, t_shader_quiet, t_shader_preload;
static volatile LONG g_rsx_shaders_pending, g_rsx_race_load_done, s_gate_passed;
static SRWLOCK s_pso_queue_lock = SRWLOCK_INIT; static CONDITION_VARIABLE s_pso_queue_cv = CONDITION_VARIABLE_INIT;
static struct { u32 frame_count; ID3D12RootSignature* vp_root_sig; } s_d3d;
static unsigned settings;
static unsigned rsx_d3d12_backend_disc_settings(void) { return settings; }
static int rsx_mem_low(void) { return 0; }
static int race; static int rsx_race_scope_now(void) { return race; }
static LONG gates; static void pso_gate_open(int sets) { (void)sets; InterlockedIncrement(&gates); }
static void ps3_name_thread(const wchar_t* n) { (void)n; }
static void rsx_bg_affinity(HANDLE t) { (void)t; }
static int rt_headlights_on(void) { return 1; }
static const char* cache; static const char* shader_cache_dir(void) { return cache; }
static const char* shader_target(const char* t) { return t; }
static int pso_file_predates_driver(const char* p) { (void)p; return 0; }
static u64 pso_hash_bytes(u64 h, const void* d, size_t n) { const u8* p = d; while (n--) { h ^= *p++; h *= 1099511628211ull; } return h; }
static u64 shader_source_key(const char* s, size_t n, const char* t, UINT f) { (void)t; (void)f; return pso_hash_bytes(77, s, n); }
typedef struct { D3D12_INPUT_ELEMENT_DESC desc; char name[32]; } PsoWarmInput;
typedef struct { u64 hash, vs_hash, ps_hash; u32 vs_bytes, ps_bytes; D3D12_GRAPHICS_PIPELINE_STATE_DESC desc; PsoWarmInput input[PSO_WARM_INPUTS]; } PsoWarmRecipe;
/* The shader is its own text here. */
static u64 guest_pso_hash(const D3D12_GRAPHICS_PIPELINE_STATE_DESC* d) {
    D3D12_GRAPHICS_PIPELINE_STATE_DESC k = *d;
    k.pRootSignature = NULL; k.VS.pShaderBytecode = k.PS.pShaderBytecode = NULL; k.InputLayout.pInputElementDescs = NULL;
    u64 h = pso_hash_bytes(1469598103934665603ull, &k, sizeof k);
    h = pso_hash_bytes(h, d->VS.pShaderBytecode, d->VS.BytecodeLength);
    return pso_hash_bytes(h, d->PS.pShaderBytecode, d->PS.BytecodeLength);
}
static const char* rdir;
static void put(u64 h, const char* ext, const void* p, size_t n) { char f[600]; snprintf(f, sizeof f, "%s/pso_%016llx.%s", rdir, h, ext); FILE* o = fopen(f, "wb"); fwrite(p, 1, n, o); fclose(o); }
static int pso_warm_read_recipe(const char* p, PsoWarmRecipe* r) { FILE* f = fopen(p, "rb"); if (!f) return 0; int ok = fread(r, 1, sizeof *r, f) == sizeof *r; fclose(f); return ok; }
static void* pso_warm_read_code(const char* d, u64 h, u32 n) { (void)d; u64* v = malloc(n); for (u32 i = 0; i < n / 8; i++) v[i] = h; return v; }
static LONG compiled;
static HRESULT d3d_compile_cached_file(const char* s, size_t n, const char* a, const char* t, UINT f, ID3DBlob** out, ID3DBlob** e, u64 h) {
    (void)a; (void)t; (void)f; (void)e; (void)h; InterlockedIncrement(&compiled);
    if (FAILED(D3DCreateBlob(n, out))) return E_FAIL;
    memcpy(ID3D10Blob_GetBufferPointer(*out), s, n); return S_OK;
}
typedef struct { ULONG n; } Fake;
static HRESULT create_guest_pso_cached_ex(const D3D12_GRAPHICS_PIPELINE_STATE_DESC* d, ID3D12PipelineState** out, int hold);
static struct {
    void (*set_begin)(const char*); u64 (*member)(u64); int (*poll)(int); int (*step)(const char*, int); u32 (*race)(const char*); int (*busy)(void); void (*stop)(void);
} s_var;
static int pso_race_set_build(const char* dir);
'''

TEST = r'''
static ULONG STDMETHODCALLTYPE rel(ID3D12PipelineState* p) { (void)p; return 0; }
static ID3D12PipelineStateVtbl vt; static ID3D12PipelineState obj = { &vt };
static void record(const D3D12_GRAPHICS_PIPELINE_STATE_DESC* d, u64 vs) {
    static __declspec(thread) PsoWarmRecipe r; memset(&r, 0, sizeof r);
    r.hash = guest_pso_hash(d); r.vs_hash = vs; r.vs_bytes = (u32)d->VS.BytecodeLength; r.ps_bytes = (u32)d->PS.BytecodeLength;
    r.desc = *d; r.desc.pRootSignature = NULL; r.desc.VS.pShaderBytecode = r.desc.PS.pShaderBytecode = NULL;
    put(r.hash, "recipe", &r, sizeof r); put(r.hash, "bin", "x", 1);
}
static HRESULT create_guest_pso_cached_ex(const D3D12_GRAPHICS_PIPELINE_STATE_DESC* d, ID3D12PipelineState** out, int hold) {
    (void)hold; record(d, *(const u64*)d->VS.pShaderBytecode); *out = &obj; return S_OK;
}
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); exit(1); } } while (0)
static u32 seed = 1; static u32 rnd(u32 n) { seed = seed * 1664525u + 1013904223u; return (seed >> 12) % n; }
enum { N = 400, PROGRAMS = 90 };
/* One of the game's draws under a setting, as vp_get_fp_pso builds it: its pipeline's hash. */
static u64 draw(int k, unsigned set, int note, int odd) {
    static char hlsl[VAR_CAP];
    seed = 5000 + k; const int prog = k % PROGRAMS;
    const u32 want = ((set & 32u) ? MV_CMASK_RT : 0u) | ((set & 128u) ? RT_CMASK_SPLIT : 0u); u32 samples = set & 15u;
    u32 bits = want; if (odd) { bits = 0; samples = 4; }     /* two players' halves: their own samples, no vectors */
    int n = sprintf(hlsl, "SamplerState rsx_samp[16] : register(s0);\nTexture2D rsx_tex0 : register(t0);\nstruct PSInput { float4 position : SV_POSITION; float4 tc0 : TEXCOORD0; };\n"
        "cbuffer PSConstants : register(b1) { float4 rsx_texscale[4]; };\nfloat4 main(PSInput input) : SV_TARGET {\n float4 _o = rsx_tex0.Sample(rsx_samp[%d], input.tc0.xy) * %d.0;\n", prog % 16, prog);
    for (int i = 0; i < prog * 20; i++) n += sprintf(hlsl + n, " _o += rsx_tex0.Sample(rsx_samp[%d], input.tc0.xy * %d.0);\n", i % 16, i);
    strcpy(hlsl + n, " return _o;\n}\n");
    const u32 units = prog % 3 ? 1u << (prog % 16) | 0x20u : 0u; const u64 bank = prog % 4 ? 0x0123456789ABCDEFull * (prog + 1) : 0;
    if (note) var_base_keep(hlsl, units, bank);
    if (bits & MV_CMASK_RT) CHECK(mv_wrap_hlsl(hlsl, sizeof hlsl, 1));
    if (bits & RT_CMASK_SPLIT) CHECK(rt_split_hlsl(hlsl, sizeof hlsl, 1, 1, 1));
    CHECK(fp_samplers_lower(hlsl, sizeof hlsl, units, bank)); const char* text = hlsl;
    const u64 shc = shader_source_key(text, strlen(text), "ps_5_0", 0);
    if (note) var_text_note(shc);
    const int blend = rnd(3) == 0, zeta = rnd(5) != 0, zwrite = rnd(4) != 0; const u32 mask = rnd(6) ? 15u : rnd(2) ? 7u : 0u;
    u64 vs[8]; for (int i = 0; i < 8; i++) vs[i] = 0x1234500000ull + rnd(50) * 0 + (u64)(k % 37);
    D3D12_GRAPHICS_PIPELINE_STATE_DESC d = {0};
    d.VS.pShaderBytecode = vs; d.VS.BytecodeLength = sizeof vs; d.PS.pShaderBytecode = text; d.PS.BytecodeLength = strlen(text);
    D3D12_RENDER_TARGET_BLEND_DESC* b = &d.BlendState.RenderTarget[0];
    b->BlendEnable = blend; b->SrcBlend = b->SrcBlendAlpha = blend ? D3D12_BLEND_SRC_ALPHA : D3D12_BLEND_ONE;
    b->DestBlend = b->DestBlendAlpha = blend ? (rnd(2) ? D3D12_BLEND_INV_SRC_ALPHA : D3D12_BLEND_DEST_COLOR) : D3D12_BLEND_ZERO;
    b->BlendOp = b->BlendOpAlpha = D3D12_BLEND_OP_ADD; b->RenderTargetWriteMask = (UINT8)mask;
    d.SampleMask = UINT_MAX; d.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE; d.RasterizerState.CullMode = rnd(3) + 1;
    d.NumRenderTargets = 1; d.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_UNORM;
    const int writes = !blend && zeta && zwrite;                  /* mv_draw_bits */
    if (bits & MV_CMASK_RT) mv_pipeline_target(&d, 1, writes);
    if (bits & RT_CMASK_SPLIT) rt_split_pipeline_targets(&d, 2, mask);
    d.DSVFormat = zeta ? DXGI_FORMAT_D24_UNORM_S8_UINT : DXGI_FORMAT_UNKNOWN; d.DepthStencilState.DepthEnable = zeta;
    d.DepthStencilState.DepthWriteMask = zeta && zwrite ? D3D12_DEPTH_WRITE_MASK_ALL : D3D12_DEPTH_WRITE_MASK_ZERO; d.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
    d.SampleDesc.Count = samples;
    const u64 h = guest_pso_hash(&d);
    if (note) { record(&d, vs[0]); var_link_note(h, shc, mask | bits | (writes ? MV_CMASK_WR : 0), 1, samples); }
    return h;
}
static u64 members[2 * N]; static int nmembers; static u64 list[2 * N]; static int nlist, builds;
static int pso_race_set_build(const char* dir) {
    s_var.set_begin(dir); nlist = 0; builds++;
    for (int i = 0; i < nmembers; i++) { const u64 m = s_var.member(members[i]); if (m) list[nlist++] = m; }
    return 1;
}
static void settle(int idle) { for (int i = 0; i < 20000 && (s_var.poll(idle) || s_var.busy()); i++) { s_var.step(rdir, idle); Sleep(1); } CHECK(!s_var.poll(idle)); }
static void change(unsigned set) { settings = set; for (int i = 0; i < 200; i++) { s_d3d.frame_count++; var_frame(); } }
static int has(u64 h) { for (int i = 0; i < nlist; i++) if (list[i] == h) return 1; return 0; }
int main(int argc, char** argv) {
    const int run = atoi(argv[1]); rdir = cache = argv[2]; const unsigned A = strtoul(argv[3], 0, 0), B = strtoul(argv[4], 0, 0);
    (void)argc; vt.Release = rel; var_init(); settings = A;
    if (run == 1) {
        pso_race_set_build(rdir); CHECK(nlist == 0);
        for (int k = 0; k < N; k++) members[nmembers++] = draw(k, A, 1, 0);
        const int odd = (A & 15u) != 4u && (A & 32u);
        if (odd) for (int k = 0; k < 20; k++) members[nmembers++] = draw(k, A, 1, 1);
        settle(1); pso_race_set_build(rdir); CHECK(nlist == nmembers && !s_var_todo_n);     /* nothing to do under the same setting */
        change(B); CHECK((u32)s_var_want == var_class_now() && s_var.poll(1) && !s_var.poll(0));
        settle(1);
        for (int k = 0; k < N; k++) if (!has(draw(k, B, 0, 0))) { printf("FAIL: pipeline %d is not what a draw asks for\n", k); return 1; }
        if (odd) for (int k = 0; k < 20; k++) CHECK(has(draw(k, A, 0, 1)));                 /* left alone */
        CHECK(nlist == nmembers); CHECK(s_var_made + s_var_had >= 0 && !s_var_failed);
        /* Threads stop once the race runs, and go on after it. */
        s_var.stop();
        printf("ok: %d pipelines of %d programs, %ld shader builds, %u texts\n", N, PROGRAMS, compiled, s_var_text_n);
        return 0;
    }
    /* From the files: the race set under B, then back to A with a race load in the way. */
    for (int k = 0; k < N; k++) members[nmembers++] = draw(k, B, 0, 0);
    settings = B; pso_race_set_build(rdir);
    CHECK(s_var_text_n >= PROGRAMS - 1 && s_var_link_n >= 2 * N - 40); CHECK(nlist == N && !s_var_todo_n && !compiled);
    s_gate_passed = 1; race = 1; change(A);
    CHECK(!s_var.poll(0)); s_gate_passed = 0;
    const u32 left = s_var.race(rdir); CHECK(left > 0);
    while (s_var.busy()) Sleep(1);
    settle(0); CHECK(gates > 0); race = 0;
    pso_race_set_build(rdir); settle(1);
    int same = 0; for (int k = 0; k < N; k++) same += has(draw(k, A, 0, 0));
    printf("ok: from the files, %d of %d for the first setting, %u made behind the gate\n", same, N, left);
    CHECK(same >= N - (int)(N / PROGRAMS + 1) && nlist >= same);      /* the program cut off is missing, no other */
    s_var.stop();
    return 0;
}
'''


def cut(text, start, end):
    a = text.index(start)
    return text[a:text.index(end, a)]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--runtime', type=Path, default=Path(os.environ.get('PS3RECOMP_DIR') or ROOT / 'scratch' / 'runtime'))
    rt = ap.parse_args().runtime
    t = backend_text(rt)
    # The first race of all is what the store learns from: it must be open before the "no race yet" way out.
    build = cut(t, 'static int pso_race_set_build(const char* dir) {', '#define RACE_SET_TAKE')
    if not -1 < build.find('s_var.set_begin(dir)') < build.index('if (!pso_race_set_on())') < build.index('if (!n '):
        sys.exit('pso_race_set_build leaves before the store is open')
    defs = ''.join(line + '\n' for line in t.split('\n')
                   if line.startswith(('#define MV_CMASK_', '#define RT_CMASK_SPLIT', '#define DLSS_CMASK_UPRES', '#define MV_SENTINEL')))
    src = (HEAD + defs + '#include "rsx_rt_split.h"\n'
           + cut(t, 'static void mv_pipeline_target(', '#include "rsx_rt_split.h"')
           + cut(t, 'static DXGI_FORMAT rt_split_format(', '/* The pixel shader of a MV_CMASK_RT pipeline')
           + cut(t, 'static int mv_wrap_hlsl(', '#include "rsx_step2b.inc"')
           + cut(t, 'static void hlsl_replace_all(', '/* RSX_CUBE_LOD_BIAS')
           + cut((rt / 'libs/video/rsx_fp_decompiler.c').read_text(encoding='utf-8').replace('\r\n', '\n'),
                 'int rsx_fp_apply_sampler_map(', 'unsigned long long g_rsx_fp_nonfinite')
           + cut(t, 'static int fp_samplers_lower(', '/* End sampler registers.')
           + (rt / 'libs/video/d3d12/variants.inc').read_text(encoding='utf-8') + TEST)
    clang = shutil.which('clang-cl') or r'C:\Program Files\LLVM\bin\clang-cl.exe'
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        (tmp / 't.c').write_text(src, encoding='utf-8')
        r = subprocess.run([clang, '/nologo', '/O2', '-w', '/I' + str(rt / 'libs/video'), 't.c', '/Fe:t.exe',
                            '/link', 'd3dcompiler.lib', 'dxguid.lib'], cwd=tmp, capture_output=True, text=True)
        if r.returncode:
            sys.exit('does not compile:\n' + '\n'.join(x for x in (r.stdout + r.stderr).split('\n') if 'error' in x)[:4000])
        # low 4 bits samples, 32 motion vectors, 128 ray tracing's targets
        cases = {'ray tracing on -> off, with an upscaler': (161, 33), 'off -> on': (33, 161), 'upscaler off -> on': (4, 33),
                 'on -> off': (33, 4), 'MSAA 4 -> 8': (4, 8), 'ray tracing without an upscaler': (4, 164)}
        jobs = []
        for i, (name, (a, b)) in enumerate(cases.items()):
            d = tmp / f'c{i}'
            d.mkdir()
            jobs.append((name, a, b, d, subprocess.Popen([tmp / 't.exe', '1', d, str(a), str(b)], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)))
        bad = 0
        second = []
        for name, a, b, d, p in jobs:
            out = p.communicate(timeout=120)[0].strip()
            print(f'{name}: {out or "crashed"}')
            bad += p.returncode != 0
            if not p.returncode:
                f = d / 'scene-text-v1.bin'
                f.write_bytes(f.read_bytes()[:-3])
                second.append((name, subprocess.Popen([tmp / 't.exe', '2', d, str(a), str(b)], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)))
        for name, p in second:
            out = p.communicate(timeout=120)[0].strip()
            print(f'{name}, next start: {out or "crashed"}')
            bad += p.returncode != 0
    print('FAILED' if bad else 'pso_variants: all good')
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
