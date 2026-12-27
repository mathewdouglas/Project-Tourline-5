"""A pixel program's reads of a shadow map become compares (libs/video/rsx_shadow_sites.h, RSX_SHADOW_TEXEL).

    python scripts/test/shadow_sites.py [--runtime DIR] [--cat FOLDER ...]

A program with four taps a fraction of a texel apart is written here by hand, decompiled, given the renderer's texel
scale and border colour, changed, and drawn by Windows' software renderer against a map of random depths at the
game's size and at twice and four times it. Each pixel must match the compare worked out here. Reads without a
scale, and projected ones, are drawn too. --cat: folders of the player's own programs (fp_*.bin); every program
that reads unit 13 must be understood in both forms; nothing is written.
"""
import argparse, os, pathlib, re, shutil, subprocess, sys, tempfile
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'diag'))
from backend_text import backend_text  # noqa: E402

REPO = pathlib.Path(__file__).resolve().parents[2]
HARNESS = r"""
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "libs/video/rsx_shadow_sites.h"
typedef unsigned int U;
@FUNCS@
extern "C" int rsx_fp_decompile(const unsigned char*, U, U, char*, U);
static int bad;
#define CHECK(x) do { if (!(x)) { printf("line %d: %s\n", __LINE__, #x); bad = 1; } } while (0)
static ID3D11Device* dev; static ID3D11DeviceContext* ctx;
static ID3DBlob* cc(const char* s, const char* e, const char* t)
{
    ID3DBlob *b = NULL, *m = NULL;
    if (FAILED(D3DCompile(s, strlen(s), NULL, NULL, NULL, e, t, 0, 0, &b, &m))) { printf("%s\n", m ? (char*)m->GetBufferPointer() : "?"); return NULL; }
    return b;
}
#define PSIN "struct PSInput { float4 position : SV_POSITION; float4 col0 : COLOR0; float4 col1 : COLOR1; float4 fog : FOG;" \
    " float4 tc0:TEXCOORD0; float4 tc1:TEXCOORD1; float4 tc2:TEXCOORD2; float4 tc3:TEXCOORD3; float4 tc4:TEXCOORD4; float4 tc5:TEXCOORD5; float4 tc6:TEXCOORD6; float4 tc7:TEXCOORD7; };\n"
/* As the renderer changes a program: texel scale, border colour, compares. Returns the reads understood. */
static int change(char* h, size_t cap, int u, int texel, int scaled, int* missed)
{
    char tn[16], fn[2000], defs[600];
    snprintf(tn, sizeof tn, strstr(h, "rsx_tex[16]") ? "rsx_tex[%d]" : "rsx_tex%d", u);
    if (texel) fp_scale_unit(h, cap, u, 0, NULL);
    fp_border_unit(h, cap, u);
    const int n = fp_shadow_sites(h, cap, u, tn, scaled, missed);
    for (char* q = h; (q = strstr(q, "rsx_TEX")) != NULL;) memcpy(q, "rsx_tex", 7);
    fp_shadow_fn(fn, u, tn, "(float4)(d >= r)", 1);
    char* ins = strstr(h, "SamplerState rsx_samp[16]"); size_t dl = strlen(fn);
    if (ins) { memmove(ins + dl, ins, strlen(ins) + 1); memcpy(ins, fn, dl); }
    dl = (size_t)snprintf(defs, sizeof defs, "cbuffer C : register(b1) { float4 rsx_texscale_hi[6]; };\n"
        "float4 rsx_bd%d(float4 c, float2 uv) { return any(uv < 0.0) || any(uv > 1.0) ? (float4)1 : c; }\n"
        "float4 rsx_bd%d(float4 c, float4 uv) { return any(uv.xy < 0.0) || any(uv.xy > 1.0) ? (float4)1 : c; }\n", u, u);
    memmove(h + dl, h, strlen(h) + 1); memcpy(h, defs, dl);
    return n;
}
enum { GW = 64, GH = 128, N = 48 };
static float* map; static int mw, mh;
static double texel(int x, int y, double r) { return x < 0 || y < 0 || x >= mw || y >= mh ? 1.0 : map[y * mw + x] >= r ? 1.0 : 0.0; }
static double tap(double u, double v, double r)          /* u, v from 0 to 1 */
{
    if (u < 0 || v < 0 || u > 1 || v > 1) return 1.0;
    double s = 0;
    for (int k = 0; k < 4; k++) {
        const double x = u * mw - 0.5 + (k & 1 ? 0.5 : -0.5), y = v * mh - 0.5 + (k & 2 ? 0.5 : -0.5), i = floor(x), j = floor(y), a = x - i, b = y - j;
        s += (1 - b) * ((1 - a) * texel((int)i, (int)j, r) + a * texel((int)i + 1, (int)j, r)) + b * ((1 - a) * texel((int)i, (int)j + 1, r) + a * texel((int)i + 1, (int)j + 1, r));
    }
    return s / 4;
}
static int draw(const char* ps, int u, double sx, double sy, float w, float* dst)
{
    char vs[2600];
    snprintf(vs, sizeof vs, PSIN "PSInput main(uint i : SV_VertexID) { PSInput o = (PSInput)0; float2 p = float2(i == 1 ? 2 : 0, i == 2 ? 2 : 0);"
        " o.position = float4(p.x * 2 - 1, 1 - p.y * 2, 0, 1); o.tc3 = float4((p.x * 1.1 - 0.05) * %.10g, (p.y * 1.1 - 0.05) * %.10g, 0.5, 1) * %.10g; return o; }", sx, sy, (double)w);
    ID3DBlob *vb = cc(vs, "main", "vs_5_0"), *pb = cc(ps, "main", "ps_5_0"); if (!vb || !pb) return 0;
    ID3D11VertexShader* v; ID3D11PixelShader* p; dev->CreateVertexShader(vb->GetBufferPointer(), vb->GetBufferSize(), NULL, &v); dev->CreatePixelShader(pb->GetBufferPointer(), pb->GetBufferSize(), NULL, &p);
    D3D11_TEXTURE2D_DESC td = {}; td.Width = mw; td.Height = mh; td.MipLevels = td.ArraySize = 1; td.Format = DXGI_FORMAT_R32_FLOAT; td.SampleDesc.Count = 1; td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA sd = { map, (UINT)mw * 4, 0 }; ID3D11Texture2D *t, *rt, *rb; ID3D11ShaderResourceView* sv; ID3D11RenderTargetView* rv; ID3D11SamplerState* ss; ID3D11Buffer* cb;
    dev->CreateTexture2D(&td, &sd, &t); dev->CreateShaderResourceView(t, NULL, &sv);
    td.Width = td.Height = N; td.Format = DXGI_FORMAT_R32G32B32A32_FLOAT; td.BindFlags = D3D11_BIND_RENDER_TARGET; dev->CreateTexture2D(&td, NULL, &rt); dev->CreateRenderTargetView(rt, NULL, &rv);
    td.BindFlags = 0; td.Usage = D3D11_USAGE_STAGING; td.CPUAccessFlags = D3D11_CPU_ACCESS_READ; dev->CreateTexture2D(&td, NULL, &rb);
    float k[24]; for (int i = 0; i < 24; i++) k[i] = i & 1 ? 1.0f / GH : 1.0f / GW;
    D3D11_BUFFER_DESC bd = {}; bd.ByteWidth = sizeof k; bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER; D3D11_SUBRESOURCE_DATA kd = { k, 0, 0 }; dev->CreateBuffer(&bd, &kd, &cb);
    D3D11_SAMPLER_DESC smp = {}; smp.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR; smp.AddressU = smp.AddressV = smp.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP; dev->CreateSamplerState(&smp, &ss);
    D3D11_VIEWPORT vp = { 0, 0, N, N, 0, 1 }; ctx->RSSetViewports(1, &vp); ctx->OMSetRenderTargets(1, &rv, NULL); ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(v, NULL, 0); ctx->PSSetShader(p, NULL, 0); ctx->PSSetShaderResources(u, 1, &sv); ctx->PSSetSamplers(u, 1, &ss); ctx->PSSetConstantBuffers(1, 1, &cb); ctx->Draw(3, 0); ctx->CopyResource(rb, rt);
    D3D11_MAPPED_SUBRESOURCE m; ctx->Map(rb, 0, D3D11_MAP_READ, 0, &m);
    for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) dst[y * N + x] = ((float*)((char*)m.pData + y * m.RowPitch))[x * 4];
    ctx->Unmap(rb, 0); ctx->ClearState();
    cb->Release(); rb->Release(); rv->Release(); rt->Release(); sv->Release(); t->Release(); ss->Release(); v->Release(); p->Release(); vb->Release(); pb->Release();
    return 1;
}
/* The text the decompiler writes for such a program (the shape is checked against real ones with --cat). */
static const double OFF[4][2] = { { -0.3125, -0.9375 }, { 0.3125, 0.9375 }, { 0.9375, -0.3125 }, { -0.9375, 0.3125 } };
static void text(char* h, int taps, int proj)
{
    int n = sprintf(h, PSIN "Texture2D    rsx_tex[16] : register(t0);\nSamplerState rsx_samp[16] : register(s0);\n"
        "float4 main(PSInput input) : SV_TARGET {\n    float4 r[4]; float s = 0; r[3] = %s;\n", proj ? "input.tc3" : "input.tc3 / input.tc3.w");
    for (int i = 0; i < taps; i++)
        n += sprintf(h + n, "    r[1] = r[3] + float4(%g, %g, 0, 0) * %d;\n    { float4 _v = (float4)(rsx_tex[13].Sample(rsx_samp[13], ((r[1]).xyzw).xy%s)); s += _v.x; }\n",
                     OFF[i][0], OFF[i][1], taps > 1, proj ? " / ((r[1]).xyzw).w" : "");
    sprintf(h + n, "    return float4(s / %d.0, 0, 0, 1);\n}\n", taps);
}
static char h[400000], was[400000]; static unsigned char uc[70000]; static float got[N * N];
int main(int argc, char** argv)
{
    if (FAILED(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_WARP, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &dev, NULL, &ctx))) { printf("no software renderer\n"); return 1; }
    srand(5);
    static const struct { int taps, proj, texel; const char* n; } form[] = {
        { 4, 0, 1, "four taps, texels" }, { 1, 0, 1, "one tap, texels" }, { 1, 1, 1, "projected, texels" }, { 1, 0, 0, "one tap, 0 to 1" }, { 1, 1, 0, "projected, 0 to 1" } };
    for (int k = 1; k <= 4; k *= 2) {
        mw = GW * k; mh = GH * k; map = (float*)malloc(sizeof(float) * mw * mh);
        for (int i = 0; i < mw * mh; i++) map[i] = (rand() >> 4 & 1) ? 0.25f : 0.75f;
        for (const auto& f : form) {
            int missed = 0; double worst = 0, before = -1;
            text(h, f.taps, f.proj); strcpy(was, h);
            CHECK(change(h, sizeof h, 13, f.texel, 1, &missed) == f.taps && !missed);
            const double sx = f.texel ? GW : 1, sy = f.texel ? GH : 1;
            CHECK(draw(h, 13, sx, sy, f.proj ? 3.0f : 1.0f, got));
            double sum[2] = { 0, 0 };
            for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) {
                const double u = ((x + 0.5) / N * 1.1 - 0.05), v = ((y + 0.5) / N * 1.1 - 0.05); double e = 0;
                for (int i = 0; i < f.taps; i++) e += tap(u + (f.taps > 1) * OFF[i][0] / GW, v + (f.taps > 1) * OFF[i][1] / GH, 0.5);
                worst = fmax(worst, fabs(got[y * N + x] - e / f.taps));
            }
            if (f.texel) {            /* RSX_SHADOW_TEXEL=0: not understood, the stored depth comes back */
                missed = 0; CHECK(change(was, sizeof was, 13, 1, 0, &missed) == (f.proj ? f.taps : 0));
                if (!f.proj) { CHECK(missed == f.taps && draw(was, 13, sx, sy, 1.0f, got)); before = 0;
                    for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) { const double u = ((x + 0.5) / N * 1.1 - 0.05), v = ((y + 0.5) / N * 1.1 - 0.05); double e = 0;
                        for (int i = 0; i < f.taps; i++) e += tap(u + (f.taps > 1) * OFF[i][0] / GW, v + (f.taps > 1) * OFF[i][1] / GH, 0.5); before = fmax(before, fabs(got[y * N + x] - e / f.taps)); } }
            }
            (void)sum;
            printf("map x%d, %-18s off by %.4f at most", k, f.n, worst); if (before >= 0) printf("; before %.2f", before); printf("\n");
            CHECK(worst < 0.02);
        }
        free(map);
    }
    /* no room: nothing is broken */
    { int missed = 0; text(h, 4, 0); const size_t n = strlen(h); CHECK(fp_shadow_sites(h, n + 1, 13, "rsx_tex[13]", 1, &missed) == 0 && missed == 4 && strlen(h) == n); }
    for (int i = 1; i < argc; i++) {
        WIN32_FIND_DATAA fd; char p[700]; snprintf(p, sizeof p, "%s/fp_*.bin", argv[i]); HANDLE k = FindFirstFileA(p, &fd); if (k == INVALID_HANDLE_VALUE) { printf("%s: no programs\n", argv[i]); return 1; }
        int progs = 0, reads = 0, four = 0, missed = 0, wrong = 0;
        do {
            snprintf(p, sizeof p, "%s/%s", argv[i], fd.cFileName); FILE* f = fopen(p, "rb"); if (!f) continue; const U n = (U)fread(uc, 1, sizeof uc, f); fclose(f);
            if (rsx_fp_decompile(uc, n, 0, was, sizeof was) <= 0 || !strstr(was, "Sample(rsx_samp[13]")) continue;
            int c = 0; for (char* q = was; (q = strstr(q, "Sample(rsx_samp[13]")) != NULL; q++) c++;
            progs++; four += c == 4;
            for (int texel = 0; texel < 2; texel++) { strcpy(h, was); reads += change(h, sizeof h, 13, texel, 1, &missed);
                if (c == 4 && texel) { ID3DBlob* b = cc(h, "main", "ps_5_0"); if (b) b->Release(); else wrong++; } }
        } while (FindNextFileA(k, &fd));
        printf("%s: %d programs read unit 13 (%d with four taps), %d reads understood, %d not\n", argv[i], progs, four, reads, missed); CHECK(!missed && !wrong && progs);
    }
    if (!bad) printf("PASS\n");
    return bad;
}
"""


def func(src, head):
    """One function of the renderer, as it is there."""
    i = src.index(head); j = src.index('{', i); depth = 0
    for k in range(j, len(src)):
        depth += {'{': 1, '}': -1}.get(src[k], 0)
        if not depth:
            return src[i:k + 1]


ap = argparse.ArgumentParser()
ap.add_argument('--runtime', default=os.environ.get('PS3RECOMP_DIR') or str(REPO / 'scratch/runtime'))
ap.add_argument('--cat', nargs='*', default=[])
a = ap.parse_args()
cc = shutil.which('clang') or r'C:\Program Files\LLVM\bin\clang.exe'
video = pathlib.Path(a.runtime) / 'libs/video'
src = backend_text(video.parents[1])
funcs = '\n'.join(func(src, x) for x in ('static int fp_scale_unit(char* hlsl, size_t cap, int u, int mip, int* mip_sites)\n{',
                                         'static int fp_border_unit_pre(char* hlsl, size_t cap, int u, const char* pre)\n{',
                                         'static int fp_border_unit(char* hlsl, size_t cap, int u)\n{'))
with tempfile.TemporaryDirectory() as d:
    d = pathlib.Path(d); (d / 't.cpp').write_text(HARNESS.replace('@FUNCS@', funcs), encoding='utf-8')
    inc = ['-I', a.runtime, '-I', a.runtime + '/include', '-I', str(video)]
    for cmd in ([cc, '-O1', '-w', '-D_CRT_SECURE_NO_WARNINGS', *inc, '-c', str(video / 'rsx_fp_decompiler.c'), '-o', str(d / 'fp.o')],
                [cc, '-std=c++17', '-O1', '-w', '-D_CRT_SECURE_NO_WARNINGS', *inc, str(d / 't.cpp'), str(d / 'fp.o'), '-ld3d11', '-ld3dcompiler', '-o', str(d / 't.exe')]):
        if subprocess.run(cmd).returncode: sys.exit('does not compile')
    sys.exit(subprocess.run([str(d / 't.exe'), *a.cat]).returncode)
