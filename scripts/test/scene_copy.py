"""The game's copy of its 3D picture to the display (rsx_scene_copy.h, RSX_SCENE_COPY).

    python scripts/test/scene_copy.py [--runtime DIR] [--elf EMAIN.ELF ...]

A program of the copy's shape is written here by hand, decompiled, changed and drawn by Windows' software renderer
from a picture of random columns. Unchanged it must lose columns; changed, every display pixel must have exactly
its own column at 1080p, 1440p, 4K and 21:9, and an inset must use every column. The second program, for a Screen
Size below 100% in the game's options, must keep the picture's place and brightness and lose little detail. --elf: the programs of that shape
in the player's own executable must be found and take the change; nothing is written.
"""
import argparse, os, pathlib, shutil, subprocess, sys, tempfile

REPO = pathlib.Path(__file__).resolve().parents[2]
HARNESS = r"""
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "libs/video/rsx_scene_copy.h"
static int bad;
#define CHECK(x) do { if (!(x)) { printf("line %d: %s\n", __LINE__, #x); bad = 1; } } while (0)
typedef unsigned int U;
static unsigned char uc[1024]; static U un;
static void word(U w) { w = (w << 16) | (w >> 16); for (int i = 3; i >= 0; i--) uc[un++] = (unsigned char)(w >> (8 * i)); }
enum { X = 0, Y = 1, Z = 2, W = 3 };
static U swz(int a, int b, int c, int d) { return (U)(a | b << 2 | c << 4 | d << 6) << 9; }
#define XYZW swz(X, Y, Z, W)
#define T(r) ((U)(r) << 2)
#undef IN
#define IN 1u
#define K 2u
#define NEG (1u << 17)
static void op(U code, U dst, U mask, U s0, U s1, U s2, U extra, const float* k)
{
    word(code << 24 | dst << 1 | mask << 9 | extra); word(s0 | 7u << 18 | 0xE4u << 21); word(s1); word(s2);
    if (k) for (int i = 0; i < 4; i++) { U v; memcpy(&v, &k[i], 4); word(v); }
}
static void program(void)
{
    static const float two[4] = { 2, 0, 0, 0 }, one[4] = { 1, 0, 0, 0 };
    un = 0;
    op(1, 1, 12, IN | swz(X, X, X, Y), XYZW, XYZW, 4u << 13, NULL);             /* MOV r1.zw, tc0.xxxy */
    op(1, 1, 2, T(1) | swz(W, W, W, W), XYZW, XYZW, 0, NULL);                   /* MOV r1.y, r1.w */
    op(0x11, 0, 8, T(1) | swz(Z, Z, Z, Z), XYZW, XYZW, 0, NULL);                /* FLR r0.w, r1.z */
    op(1, 1, 1, T(0) | swz(W, W, W, W), XYZW | 1u << 28, XYZW, 0, NULL);        /* MOV r1.x, r0.w * 2 */
    op(3, 0, 8, T(1) | swz(Z, Z, Z, Z), T(0) | XYZW | NEG, XYZW, 0, NULL);      /* ADD r0.w, r1.z, -r0.w */
    op(0x17, 2, 7, T(1) | XYZW, XYZW, XYZW, 0, NULL);                           /* TEX r2.xyz, r1 */
    op(3, 1, 3, T(1) | XYZW, K | swz(X, Y, X, X), XYZW, 0, two);                /* ADD r1.xy, r1, (2, 0) */
    op(0x17, 1, 7, T(1) | XYZW, XYZW, XYZW, 0, NULL);                           /* TEX r1.xyz, r1 */
    op(2, 1, 7, T(0) | swz(W, W, W, W), T(1) | XYZW, XYZW, 0, NULL);            /* MUL r1.xyz, r0.w, r1 */
    op(3, 3, 8, T(0) | swz(W, W, W, W) | NEG, K | swz(X, X, X, X), XYZW, 0, one); /* ADD r3.w, 1, -r0.w */
    op(4, 0, 7, T(2) | XYZW, T(3) | swz(W, W, W, W), T(1) | XYZW, 1, NULL);     /* MAD r0.xyz, r2, r3.w, r1; END */
}
static ID3D11Device* dev; static ID3D11DeviceContext* ctx;
static ID3DBlob* cc(const char* s, const char* e, const char* t)
{
    ID3DBlob *b = NULL, *m = NULL;
    if (FAILED(D3DCompile(s, strlen(s), NULL, NULL, NULL, e, t, 0, 0, &b, &m))) { printf("%s\n", m ? (char*)m->GetBufferPointer() : "?"); exit(1); }
    return b;
}
/* the program for a smaller Screen Size: each sample interpolated by itself */
static void program_n(void)
{
    static const float nr[4] = { -0.5f, 0, 0.5f, 0 }, fr[4] = { 1.5f, 0, 2.5f, 0 }, one[4] = { 1, 0, 0, 0 };
    un = 0;
    op(1, 3, 15, IN | XYZW, XYZW, XYZW, 4u << 13, NULL);                          /* MOV r3, tc0 */
    op(0x11, 0, 12, T(3) | swz(X, X, X, Y), XYZW, XYZW, 0, NULL);                 /* FLR r0.zw, r3.xxxy */
    op(3, 4, 12, T(3) | swz(X, X, X, Y), T(0) | XYZW | NEG, XYZW, 0, NULL);       /* ADD r4.zw, r3.xxxy, -r0 */
    op(1, 5, 3, T(0) | swz(Z, W, Z, Z), XYZW | 1u << 28, XYZW, 0, NULL);          /* MOV r5.xy, r0.zw * 2 */
    op(3, 5, 8, T(4) | swz(Z, Z, Z, Z) | NEG, K | swz(X, X, X, X), XYZW, 0, one); /* ADD r5.w, 1, -r4.z */
    op(1, 5, 4, T(3) | XYZW, XYZW, XYZW, 0, NULL);                                /* MOV r5.z, r3.z */
    op(3, 2, 7, T(5) | swz(X, Z, Y, W), K | XYZW, XYZW, 0, nr);                   /* ADD r2.xyz, r5.xzyw, (-0.5, 0, 0.5) */
    op(3, 3, 7, T(5) | swz(X, Z, Y, W), K | XYZW, XYZW, 0, fr);                   /* ADD r3.xyz, r5.xzyw, (1.5, 0, 2.5) */
    op(0x17, 6, 7, T(3) | XYZW, XYZW, XYZW, 0, NULL);                             /* TEX r6, r3 */
    op(2, 7, 7, T(4) | swz(Z, Z, Z, Z), T(6) | XYZW, XYZW, 0, NULL);              /* MUL r7.xyz, r4.z, r6 */
    op(3, 7, 8, T(4) | XYZW | NEG, K | swz(X, X, X, X), XYZW, 0, one);            /* ADD r7.w, 1, -r4.w */
    op(1, 0, 4, T(2) | XYZW, XYZW, XYZW, 0, NULL);                                /* MOV r0.z, r2.z */
    op(0x17, 6, 7, T(2) | XYZW, XYZW, XYZW, 0, NULL);                             /* TEX r6, r2 */
    op(4, 8, 7, T(5) | swz(W, W, W, W), T(6) | XYZW, T(7) | XYZW, 0, NULL);       /* MAD r8.xyz, r5.w, r6, r7 */
    op(1, 0, 8, T(3) | XYZW, XYZW, XYZW, 0, NULL);                                /* MOV r0.w, r3.w */
    op(0x17, 6, 7, T(0) | swz(Z, W, Z, Z), XYZW, XYZW, 0, NULL);                  /* TEX r6, r0.zw */
    op(4, 8, 7, T(6) | XYZW, T(7) | swz(W, W, W, W), T(8) | XYZW, 0, NULL);       /* MAD r8.xyz, r6, r7.w, r8 */
    op(0x17, 6, 7, T(3) | swz(Z, W, Z, Z), XYZW, XYZW, 0, NULL);                  /* TEX r6, r3.zw */
    op(4, 0, 7, T(6) | XYZW, T(4) | swz(W, W, W, W) | 5u << 28, T(8) | XYZW, 1, NULL); /* MAD r0.xyz, (r6 * r4.w + r8) / 2; END */
}
static int smaller;                                                              /* draw() for program_n */
/* Draws the w x h picture `src` into dw x dh pixels; gw: the game's display width there, pw: the picture's pixels (each two samples). */
static void draw(const char* hlsl, const unsigned char* src, int w, int h, int dw, int dh, double gw, double pw, float* dst)
{
    static char ps[200000]; char num[96];
    /* the renderer's texel scale: "(..).xy)" -> "(..).xy * scale)" */
    snprintf(num, sizeof num, ").xy * float2(%.10g, %.10g))", 0.5 / pw, 1.0 / 18.0);
    size_t n = 0;
    for (const char* q = hlsl; *q;) { if (!strncmp(q, ").xy)", 5)) { strcpy(ps + n, num); n += strlen(num); q += 5; } else ps[n++] = *q++; }
    ps[n] = 0;
    char vs[2600]; const double s = pw / gw;
    snprintf(vs, sizeof vs,
        "struct PSInput { float4 position : SV_POSITION; float4 col0 : COLOR0; float4 col1 : COLOR1; float4 fog : FOG;"
        " float4 tc0:TEXCOORD0; float4 tc1:TEXCOORD1; float4 tc2:TEXCOORD2; float4 tc3:TEXCOORD3; float4 tc4:TEXCOORD4; float4 tc5:TEXCOORD5; float4 tc6:TEXCOORD6; float4 tc7:TEXCOORD7; };"
        "PSInput main(uint i : SV_VertexID) { PSInput o = (PSInput)0; float2 p = float2(i == 1 ? 2 : 0, i == 2 ? 2 : 0);"
        " o.position = float4(p.x * 2 - 1, 1 - p.y * 2, 0, 1); o.tc0 = float4(%.10g * (p.x * %.10g - 0.5) + 0.5, p.y * 18.0, 0, 1);%s return o; }", s, gw,
        smaller ? " o.tc0 = float4(o.tc0.x + X, o.tc0.x + X - 0.5, o.tc0.y, o.tc0.y);" : "");
    for (char* q = vs; (q = strstr(q, "+ X"));) { char t[2600]; strcpy(t, q + 3); q += sprintf(q, "+ %.6f", 0.5 * s - 0.5); strcpy(q, t); }
    ID3DBlob *vb = cc(vs, "main", "vs_5_0"), *pb = cc(ps, "main", "ps_5_0");
    ID3D11VertexShader* v; ID3D11PixelShader* p; dev->CreateVertexShader(vb->GetBufferPointer(), vb->GetBufferSize(), NULL, &v); dev->CreatePixelShader(pb->GetBufferPointer(), pb->GetBufferSize(), NULL, &p);
    D3D11_TEXTURE2D_DESC td = {}; td.Width = w; td.Height = h; td.MipLevels = td.ArraySize = 1; td.Format = DXGI_FORMAT_R8G8B8A8_UNORM; td.SampleDesc.Count = 1; td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA sd = { src, (UINT)w * 4, 0 }; ID3D11Texture2D *t, *rt, *rb; ID3D11ShaderResourceView* sv; ID3D11RenderTargetView* rv; ID3D11SamplerState* ss;
    dev->CreateTexture2D(&td, &sd, &t); dev->CreateShaderResourceView(t, NULL, &sv);
    td.Width = dw; td.Height = dh; td.Format = DXGI_FORMAT_R32G32B32A32_FLOAT; td.BindFlags = D3D11_BIND_RENDER_TARGET; dev->CreateTexture2D(&td, NULL, &rt); dev->CreateRenderTargetView(rt, NULL, &rv);
    td.BindFlags = 0; td.Usage = D3D11_USAGE_STAGING; td.CPUAccessFlags = D3D11_CPU_ACCESS_READ; dev->CreateTexture2D(&td, NULL, &rb);
    D3D11_SAMPLER_DESC smp = {}; smp.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR; smp.AddressU = smp.AddressV = smp.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP; smp.MaxLOD = 0; dev->CreateSamplerState(&smp, &ss);
    D3D11_VIEWPORT vp = { 0, 0, (float)dw, (float)dh, 0, 1 }; ctx->RSSetViewports(1, &vp); ctx->OMSetRenderTargets(1, &rv, NULL); ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(v, NULL, 0); ctx->PSSetShader(p, NULL, 0); ctx->PSSetShaderResources(0, 1, &sv); ctx->PSSetSamplers(0, 1, &ss); ctx->Draw(3, 0); ctx->CopyResource(rb, rt);
    D3D11_MAPPED_SUBRESOURCE m; ctx->Map(rb, 0, D3D11_MAP_READ, 0, &m);
    for (int y = 0; y < dh; y++) for (int x = 0; x < dw; x++) dst[y * dw + x] = ((float*)((char*)m.pData + y * m.RowPitch))[x * 4];
    ctx->Unmap(rb, 0); ctx->ClearState();
    rb->Release(); rv->Release(); rt->Release(); sv->Release(); t->Release(); ss->Release(); v->Release(); p->Release(); vb->Release(); pb->Release();
}
static char was[100000], now[100000], tap[100000];
int main(int argc, char** argv)
{
    program();
    U shape = scene_copy_shape(uc, rsx_fp_program_size(uc, sizeof uc)); CHECK(shape == 1u);
    CHECK(rsx_fp_decompile(uc, sizeof uc, 0x40, was, sizeof was) > 0); strcpy(now, was);
    /* what DLSS and FSR frames had until 0.8.2: one bilinear tap */
    strcpy(tap, "#define _rid_(x) (x)\n"); strcat(tap, was); { char* f = strstr(tap, "floor("); CHECK(f != NULL); memcpy(f, "_rid_(", 6); }
    CHECK(scene_copy_apply(now, sizeof now, shape) == 1);
    { static char no[100000]; strcpy(no, was); CHECK(!scene_copy_apply(no, strlen(no) + 40, shape) && !strcmp(no, was)); CHECK(!scene_copy_apply(no, sizeof no, 0) && !strcmp(no, was)); }
    { unsigned char k[1024]; memcpy(k, uc, sizeof k); U sz = rsx_fp_program_size(uc, sizeof uc); CHECK(!scene_copy_shape(uc + 48, sz - 48)); CHECK(!scene_copy_shape(uc, 90)); }
    if (FAILED(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_WARP, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &dev, NULL, &ctx))) { printf("no software renderer\n"); return 1; }
    static unsigned char src[3840 * 36 * 4]; static float a[3840 * 36], b[3840 * 36], c[3840 * 36];
    static const struct { int w, h; double gw, pw; const char* n; } size[] = {
        { 1920, 18, 1920, 1280, "1080p" }, { 2560, 24, 1920, 1280, "1440p" }, { 3840, 36, 1920, 1280, "4K" }, { 3440, 24, 2580, 1720, "3440x1440" }, { 1728, 18, 1728, 1152, "1080p with the margin" } };
    for (const auto& z : size) {
        srand(7); for (int i = 0; i < z.w * z.h; i++) { src[i * 4] = src[i * 4 + 1] = src[i * 4 + 2] = (unsigned char)(rand() >> 4); src[i * 4 + 3] = 255; }
        draw(was, src, z.w, z.h, z.w, z.h, z.gw, z.pw, a); draw(now, src, z.w, z.h, z.w, z.h, z.gw, z.pw, b); draw(tap, src, z.w, z.h, z.w, z.h, z.gw, z.pw, c);
        double ea = 0, eb = 0, ec = 0; for (int i = 0; i < z.w * z.h; i++) { ea += fabs(a[i] * 255 - src[i * 4]); eb = fmax(eb, fabs(b[i] * 255 - src[i * 4])); ec += fabs(c[i] * 255 - src[i * 4]); }
        printf("%-22s off by, of 255: the game's %5.1f, one tap (DLSS, FSR until 0.8.2) %5.1f, now %.3f at most\n", z.n, ea / (z.w * z.h), ec / (z.w * z.h), eb);
        CHECK(ea / (z.w * z.h) > 20); CHECK(eb < 0.01);
        /* an inset half as wide and high: how much of each of 8 neighbouring columns arrives */
        double lo[2] = { 9, 9 }, hi[2] = { 0, 0 };
        for (int k = 0; k < 8; k++) {
            for (int i = 0; i < z.w * z.h; i++) src[i * 4] = src[i * 4 + 1] = src[i * 4 + 2] = i % z.w % 8 == k ? 255 : 0;
            for (int v = 0; v < 2; v++) { draw(v ? now : was, src, z.w, z.h, z.w / 2, z.h / 2, z.gw / 2, z.pw, a); double s = 0; for (int i = 0; i < z.w / 2 * (z.h / 2); i++) s += a[i]; s *= 8.0 / (z.w / 2 * (z.h / 2)); lo[v] = fmin(lo[v], s); hi[v] = fmax(hi[v], s); }
        }
        printf("%-22s an inset takes of each column: the game's %.2f to %.2f; now %.2f to %.2f\n", "", lo[0], hi[0], lo[1], hi[1]);
        CHECK(lo[1] > 0.9 && hi[1] < 1.1);
    }
    /* Screen Size 99%, 95% and 90% at 4K, and 99% at 1080p */
    program_n(); shape = scene_copy_shape(uc, rsx_fp_program_size(uc, sizeof uc)); CHECK(shape == 5u); smaller = 1;
    CHECK(rsx_fp_decompile(uc, sizeof uc, 0x40, was, sizeof was) > 0); strcpy(now, was); CHECK(scene_copy_apply(now, sizeof now, shape) == 1);
    strcpy(tap, "#define _rid_(x) (x)\n"); strcat(tap, was); { char* f = strstr(tap, "floor("); CHECK(f != NULL); memcpy(f, "_rid_(", 6); }
    static const struct { int w, h, dw, dh; double gw; const char* n; } less[] = {
        { 3840, 36, 3800, 36, 1900, "99% at 4K" }, { 3840, 36, 3648, 34, 1824, "95% at 4K" }, { 3840, 36, 3456, 32, 1728, "90% at 4K" }, { 1920, 18, 1900, 18, 1900, "99% at 1080p" } };
    for (const auto& z : less) {
        const char* const text[3] = { was, tap, now }; static float o[3][3840 * 36]; double keep[3], ramp = 0, flat = 0;
        srand(7); for (int x = 0; x < z.w; x++) { const int g = 128 + ((rand() >> 4) % 101) - 50; for (int y = 0; y < z.h; y++) { int i = (y * z.w + x) * 4; src[i] = src[i + 1] = src[i + 2] = (unsigned char)g; src[i + 3] = 255; } }
        double full = 0; for (int x = 1; x < z.w; x++) full += fabs((double)src[x * 4] - src[x * 4 - 4]); full /= z.w - 1;
        for (int v = 0; v < 3; v++) {                    /* column-to-column detail left in the worst 60 columns */
            draw(text[v], src, z.w, z.h, z.dw, z.dh, z.gw, 1280, o[v]); keep[v] = 9; const float* m = o[v] + z.dh / 2 * z.dw;
            for (int x = 1; x + 60 < z.dw; x += 30) { double s = 0; for (int i = 0; i < 60; i++) s += fabs(m[x + i] - m[x + i - 1]) * 255; keep[v] = fmin(keep[v], s / 60 / full); }
        }
        for (int i = 0; i < z.w * z.h; i++) src[i * 4] = src[i * 4 + 1] = src[i * 4 + 2] = (unsigned char)(i % z.w * 255 / z.w);
        draw(was, src, z.w, z.h, z.dw, z.dh, z.gw, 1280, o[0]); draw(now, src, z.w, z.h, z.dw, z.dh, z.gw, 1280, o[2]);
        for (int i = 0; i < z.dw * z.dh; i++) ramp = fmax(ramp, fabs(o[0][i] - o[2][i]) * 255);
        for (int i = 0; i < z.w * z.h; i++) src[i * 4] = src[i * 4 + 1] = src[i * 4 + 2] = 77;
        draw(now, src, z.w, z.h, z.dw, z.dh, z.gw, 1280, o[2]); for (int i = 0; i < z.dw * z.dh; i++) flat = fmax(flat, fabs(o[2][i] * 255 - 77));
        printf("%-22s detail left where it is worst: the game's %.2f, one tap %.2f, now %.2f; a ramp off by %.2f, a flat picture by %.4f of 255\n", z.n, keep[0], keep[1], keep[2], ramp, flat);
        CHECK(keep[2] > keep[0] * 1.3 && keep[2] > 0.45); CHECK(ramp < 1.6); CHECK(flat < 0.01);
    }
    for (int i = 1; i < argc; i++) {
        FILE* f = fopen(argv[i], "rb"); if (!f) { printf("%s: not there\n", argv[i]); return 1; }
        fseek(f, 0, SEEK_END); long len = ftell(f); rewind(f); unsigned char* e = (unsigned char*)calloc(1, (size_t)len + 2048); if (fread(e, 1, (size_t)len, f) != (size_t)len) return 1; fclose(f);
        int found = 0, done = 0; long last = -99;
        for (long o = 0; o + 96 < len; o += 4) { U s = scene_copy_shape(e + o, rsx_fp_program_size(e + o, 1040)); if (!s) continue;
            if (o - last > 32) { found++; static char h[100000]; if (rsx_fp_decompile(e + o, 1040, 0, h, sizeof h) > 0) done += scene_copy_apply(h, sizeof h, s); } last = o; }
        printf("%s: %d programs of this shape, %d take the change\n", argv[i], found, done); CHECK(found >= 4 && done == found); free(e);
    }
    if (!bad) printf("PASS\n");
    return bad;
}
"""
ap = argparse.ArgumentParser()
ap.add_argument("--runtime", default=os.environ.get("PS3RECOMP_DIR") or str(REPO / "scratch/runtime"))
ap.add_argument("--elf", nargs="*", default=[])
a = ap.parse_args()
cc = shutil.which("clang") or r"C:\Program Files\LLVM\bin\clang.exe"
with tempfile.TemporaryDirectory() as d:
    d = pathlib.Path(d); (d / "t.cpp").write_text(HARNESS); inc = ["-I", a.runtime, "-I", a.runtime + "/include", "-I", a.runtime + "/libs/video"]
    video = pathlib.Path(a.runtime) / "libs/video/rsx_fp_decompiler.c"
    for cmd in ([cc, "-O1", "-w", "-D_CRT_SECURE_NO_WARNINGS", *inc, "-c", str(video), "-o", str(d / "fp.o")],
                [cc, "-std=c++17", "-O1", "-Wall", "-Wno-unused-function", "-Wno-char-subscripts", "-Wno-missing-braces", "-D_CRT_SECURE_NO_WARNINGS", *inc, str(d / "t.cpp"), str(d / "fp.o"), "-ld3d11", "-ld3dcompiler", "-o", str(d / "t.exe")]):
        if subprocess.run(cmd).returncode: sys.exit("does not compile")
    sys.exit(subprocess.run([str(d / "t.exe"), *a.elf]).returncode)
