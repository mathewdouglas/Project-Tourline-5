#!/usr/bin/env python3
"""Verify and benchmark RSX_DXC_FAST=1 (-O1, thread-local IDxcCompiler3,
-Qstrip_reflect, -Qstrip_debug) vs RSX_DXC_FAST=0 (legacy -O3 + per-call
DxcCreateInstance) using the ACTUAL production GT5_DXC_BEGIN..GT5_DXC_END
block from libs/video/rsx_d3d12_backend.c."""
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'diag'))
from backend_text import backend_text  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
RT = Path(os.environ.get("PS3RECOMP_DIR", str(ROOT.parent / "ps3recomp-tourline5")))
CLANG = Path(r"C:\Program Files\LLVM\bin\clang-cl.exe")

DXC_DIRS = [
    ROOT / "third_party" / "dxc",
    Path(r"D:\pt5-release\061-perf\rc-104\src\build"),
    Path(r"C:\Users\GGPC\.t3\worktrees\GT5-work\0.4.0-75b91944cdde3be8\third_party\dxc"),
]


def find_dxc_dir() -> Path:
    for d in DXC_DIRS:
        if (d / "dxcompiler.dll").exists() and (d / "dxil.dll").exists():
            return d
    raise FileNotFoundError("dxcompiler.dll / dxil.dll not found")


def make_synthetic_fp_hlsl(n_ops: int = 180) -> str:
    """Build a realistic decompiled PS3 fragment shader (~25 KB HLSL)."""
    lines = [
        "Texture2D rsx_tex[16] : register(t0);",
        "SamplerState rsx_samp[16] : register(s0);",
        "cbuffer FpCb : register(b1) { float4 rsx_ts[5]; float4 fp_k[64]; };",
        "struct PSIn { float4 pos : SV_Position; float4 uv0 : TEXCOORD0; float4 uv1 : TEXCOORD1; float4 col : COLOR0; };",
        "float4 main(PSIn i) : SV_Target0 {",
        "  float4 r0 = i.col, r1 = i.uv0, r2 = i.uv1, r3 = fp_k[0], r4 = fp_k[1], r5 = fp_k[2];",
        "  float4 t0 = rsx_tex[0].Sample(rsx_samp[0], i.uv0.xy * rsx_ts[0].xy);",
        "  float4 t1 = rsx_tex[1].Sample(rsx_samp[1], i.uv1.xy * rsx_ts[1].xy);",
        "  float4 t2 = rsx_tex[2].Sample(rsx_samp[2], i.uv0.zw * rsx_ts[2].xy);",
    ]
    for k in range(n_ops):
        a = k % 6
        b = (k + 1) % 6
        c = (k + 2) % 6
        kc = k % 64
        if k % 5 == 0:
            lines.append(f"  r{a} = saturate(r{b} * fp_k[{kc}] + r{c} * t{k % 3});")
        elif k % 5 == 1:
            lines.append(f"  r{a} = float4(dot(r{b}.xyz, r{c}.xyz), r{b}.y - r{c}.z, r{b}.z * r{c}.x, r{a}.w);")
        elif k % 5 == 2:
            lines.append(f"  r{a} = r{b} * rsqrt(max(dot(r{c}, r{c}), 1e-6)) + fp_k[{kc}];")
        elif k % 5 == 3:
            lines.append(f"  r{a} = lerp(r{b}, t{k % 3}, saturate(r{c}.w));")
        else:
            lines.append(f"  r{a} = (r{a} == r{a}) ? (r{a} + r{b} * 0.25) : float4(0,0,0,0);")
    lines.append("  float4 outc = r0 + r1 * 0.5 + r2 * 0.25 + r3 * 0.125 + r4 * 0.0625 + r5 * 0.03125;")
    lines.append("  return (outc == outc) ? outc : float4(0,0,0,1);")
    lines.append("}")
    return "\n".join(lines) + "\n"


def main() -> int:
    src = backend_text(RT)
    block = src[src.index("/* GT5_DXC_BEGIN:"):src.index("/* GT5_DXC_END */")]
    dxc_dir = find_dxc_dir()
    hlsl = make_synthetic_fp_hlsl(180)
    print(f"Synthetic PS3 FP HLSL: {len(hlsl)} bytes, DXC dir: {dxc_dir}")

    harness = rf'''
#include <windows.h>
#include <d3d12.h>
#include <d3dcompiler.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#pragma comment(lib, "d3dcompiler.lib")

typedef uint64_t u64;
static struct {{ ID3D12Device* device; }} s_d3d;
static u64 shader_source_key(const char* s, size_t n, const char* t, UINT f) {{
    (void)s; (void)n; (void)t; (void)f; return 1;
}}

{block}

static char s_hlsl[262144];

int main(int argc, char** argv)
{{
    if (argc < 2) return 2;
    FILE* f = fopen(argv[1], "rb");
    if (!f) return 3;
    size_t n = fread(s_hlsl, 1, sizeof(s_hlsl) - 1, f);
    fclose(f);
    s_hlsl[n] = 0;

    HMODULE v = LoadLibraryA("dxil.dll");
    HMODULE c = LoadLibraryA("dxcompiler.dll");
    if (!v || !c) {{ fprintf(stderr, "missing dxil/dxcompiler\n"); return 4; }}
    s_dxc_create = (RsxDxcCreate)(void*)GetProcAddress(c, "DxcCreateInstance");
    if (!s_dxc_create) return 5;

    UINT flags = 0u;
    const char* opt = getenv("BENCH_OPT");
    if (opt && opt[0] == '0') flags = D3DCOMPILE_OPTIMIZATION_LEVEL0;

    /* Warmup 1 compile */
    ID3DBlob* b = NULL; ID3DBlob* e = NULL;
    HRESULT hr = shader_compile_dxc(s_hlsl, n, "ps_6_0", flags, &b, &e);
    if (FAILED(hr) || !b) {{
        fprintf(stderr, "compile failed hr=0x%08lX err=%s\n", (unsigned long)hr,
                e ? (const char*)e->lpVtbl->GetBufferPointer(e) : "?");
        return 6;
    }}
    size_t blob_sz = b->lpVtbl->GetBufferSize(b);
    b->lpVtbl->Release(b);
    if (e) e->lpVtbl->Release(e);

    LARGE_INTEGER fq, t0, t1;
    QueryPerformanceFrequency(&fq);
    QueryPerformanceCounter(&t0);
    const int ITERS = 10;
    for (int i = 0; i < ITERS; i++) {{
        b = NULL; e = NULL;
        hr = shader_compile_dxc(s_hlsl, n, "ps_6_0", flags, &b, &e);
        if (FAILED(hr) || !b) return 7;
        b->lpVtbl->Release(b);
        if (e) e->lpVtbl->Release(e);
    }}
    QueryPerformanceCounter(&t1);
    double ms = (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)fq.QuadPart / ITERS;
    printf("RSX_DXC_FAST=%s BENCH_OPT=%s -> %.2f ms/shader (blob=%zu bytes)\n",
           getenv("RSX_DXC_FAST") ? getenv("RSX_DXC_FAST") : "default",
           opt ? opt : "default", ms, blob_sz);
    return 0;
}}
'''
    with tempfile.TemporaryDirectory() as td:
        td = Path(td)
        for dll in ("dxil.dll", "dxcompiler.dll"):
            shutil.copy2(dxc_dir / dll, td / dll)
        (td / "fp.hlsl").write_text(hlsl, encoding="utf-8")
        (td / "bench.c").write_text(harness, encoding="utf-8")
        exe = td / "bench.exe"
        subprocess.check_call([
            str(CLANG), "/nologo", "/O2", "-D_CRT_SECURE_NO_WARNINGS",
            str(td / "bench.c"), f"/Fe{exe}"
        ])
        for fast, opt in [("0", "default"), ("1", "default"), ("1", "0")]:
            env = os.environ.copy()
            env["RSX_DXC_FAST"] = fast
            if opt != "default":
                env["BENCH_OPT"] = opt
            else:
                env.pop("BENCH_OPT", None)
            rc = subprocess.call([str(exe), str(td / "fp.hlsl")], cwd=td, env=env)
            if rc != 0:
                return rc
    return 0


if __name__ == "__main__":
    sys.exit(main())
