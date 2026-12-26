/*
 * Project Tourline 5 — AMD FSR 3.1 D3D12 Plug-in (pt5_upscale_fsr.dll)
 *
 * Implements the pure-C ABI in rsx_upscale_plugin.h (the same v1 exports as
 * pt5_upscale_dlss.dll) on top of AMD's FidelityFX API (FidelityFX SDK v1.1.4,
 * MIT; signed amd_fidelityfx_dx12.dll loaded at run time, so this DLL has no
 * link-time dependency on it). The renderer gives it exactly what it gives DLSS:
 * the scene colour, the depth copy, the motion vectors (s_mv_tex, R16G16_FLOAT,
 * previous minus current in render pixels, jitter removed) and the jitter in
 * render pixels.
 *
 * FFX has no R16G16B16A16_UNORM surface format (the renderer's scene target) and
 * reads R24G8 depth as integers, so one compute pass copies colour to
 * R16G16B16A16_FLOAT and depth to R32_FLOAT before FSR, and a second copies
 * FSR's FLOAT output into the renderer's output texture. Compute leaves the
 * renderer's render targets alone; the renderer restores its descriptor heaps,
 * root signature and pipeline state after every eval.
 *
 * Environment (read at feature creation):
 *   RSX_FSR_COLOR=ldr|srgb|hdr  colour range (default: hdr with the port's HDR output, else ldr)
 *   RSX_FSR_SHARPNESS=<0..1>     RCAS sharpening (0 or unset: off)
 *   RSX_FSR_DEBUG=1              FFX debug checking, messages to stderr
 *   RSX_FSR_FG_VIEW=1|2          frame generation: 1 marks generated frames, 2 AMD's debug view
 *
 * Frame generation (pt5_fg_*) runs on any DirectX 12 GPU, also beside the DLSS
 * upscaler. AMD's swap chain is not used: NO_SWAPCHAIN_CONTEXT_NOTIFY makes the
 * context only interpolate, into the renderer's texture and on its command list,
 * and the renderer presents the frame as it does DLSS-G's.
 */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <d3d12.h>
#include <d3dcompiler.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>

#include "ffx_api/ffx_api.h"
#include "ffx_api/ffx_api_loader.h"
#include "ffx_api/ffx_upscale.h"
#include "ffx_api/ffx_framegeneration.h"
#include "ffx_api/dx12/ffx_api_dx12.h"
#include "rsx_upscale_plugin.h"

#define PT5_EXPORT extern "C" __declspec(dllexport)

static const uint32_t kRingSets = 16;   /* descriptor sets, one per eval, reused after 16 */
static const uint32_t kSetSize  = 4;    /* t0, t1, u0, u1 */

static bool                       s_inited = false;
static ID3D12Device*              s_dev    = nullptr;
static HMODULE                    s_mod    = nullptr;
static ffxFunctions               s_ffx    = {};
static ffxContext                 s_ctx    = nullptr;
static ID3D12RootSignature*       s_rs     = nullptr;
static ID3D12PipelineState*       s_pso_in = nullptr;
static ID3D12PipelineState*       s_pso_in_dep = nullptr;
static ID3D12PipelineState*       s_pso_out = nullptr;
static ID3D12DescriptorHeap*      s_heap   = nullptr;
static UINT                       s_inc    = 0;
static uint32_t                   s_ring   = 0;
static ID3D12Resource*            s_col    = nullptr;   /* R16G16B16A16_FLOAT, render size (lazy) */
static ID3D12Resource*            s_dep    = nullptr;   /* R32_FLOAT, render size */
static ID3D12Resource*            s_out    = nullptr;   /* R16G16B16A16_FLOAT, output size (lazy) */
static uint32_t                   s_in_w = 0, s_in_h = 0, s_out_w = 0, s_out_h = 0;
static uint32_t                   s_disp_flags = 0;
static int                        s_direct = 1;         /* RSX_FSR_DIRECT=0 forces legacy copies */
static float                      s_sharp  = 0.0f;
static uint64_t                   s_evals  = 0;

static ffxContext                 s_fg_ctx = nullptr;
static uint32_t                   s_fg_flags = 0;
static bool                       s_fg_hdr = false;     /* HDR10 pictures (R10G10B10A2, PQ) */
static uint64_t                   s_fg_evals = 0;

static void set_reason(char* out, size_t cap, const char* msg)
{
    if (!out || cap == 0) return;
    snprintf(out, cap, "%s", msg ? msg : "");
}

static void ffx_message(uint32_t type, const wchar_t* msg)
{
    fprintf(stderr, "[fsr] ffx %s: %ls\n", type == FFX_API_MESSAGE_TYPE_ERROR ? "error" : "warning", msg ? msg : L"");
}

template <class T> static void release(T*& p) { if (p) { p->Release(); p = nullptr; } }

/* The render scale per mode is the renderer's (DLSS's): the texture LOD bias
 * derived from it is part of the root signature and so of every pipeline key. */
static float mode_scale(int32_t mode)
{
    switch (mode) {
    case PT5_UPSCALE_QUALITY:    return 1.0f / 1.5f;
    case PT5_UPSCALE_BALANCED:   return 0.58f;
    case PT5_UPSCALE_PERF:       return 0.50f;
    case PT5_UPSCALE_ULTRA_PERF: return 1.0f / 3.0f;
    default:                     return 1.0f;
    }
}

static const char kCs[] =
    "cbuffer C : register(b0) { uint2 size; };\n"
    "Texture2D<float4> c_in : register(t0);\n"
    "Texture2D<float> d_in : register(t1);\n"
    "RWTexture2D<float4> c_out : register(u0);\n"
    "RWTexture2D<float> d_out : register(u1);\n"
    "[numthreads(8, 8, 1)] void cs_in(uint3 id : SV_DispatchThreadID) {\n"
    "  if (id.x >= size.x || id.y >= size.y) return;\n"
    "  c_out[id.xy] = c_in.Load(int3(id.xy, 0));\n"
    "  d_out[id.xy] = d_in.Load(int3(id.xy, 0));\n"
    "}\n"
    "[numthreads(8, 8, 1)] void cs_in_dep(uint3 id : SV_DispatchThreadID) {\n"
    "  if (id.x >= size.x || id.y >= size.y) return;\n"
    "  d_out[id.xy] = d_in.Load(int3(id.xy, 0));\n"
    "}\n"
    "[numthreads(8, 8, 1)] void cs_out(uint3 id : SV_DispatchThreadID) {\n"
    "  if (id.x >= size.x || id.y >= size.y) return;\n"
    "  c_out[id.xy] = c_in.Load(int3(id.xy, 0));\n"
    "}\n";

static bool is_ffx_native_color(DXGI_FORMAT f)
{
    switch (f) {
    case DXGI_FORMAT_R16G16B16A16_FLOAT:
    case DXGI_FORMAT_R8G8B8A8_UNORM:
    case DXGI_FORMAT_B8G8R8A8_UNORM:
    case DXGI_FORMAT_R11G11B10_FLOAT:
    case DXGI_FORMAT_R10G10B10A2_UNORM:
        return true;
    default:
        return false;
    }
}

static bool make_pipelines(char* reason, size_t cap)
{
    D3D12_DESCRIPTOR_RANGE rg[2] = {};
    rg[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV; rg[0].NumDescriptors = 2;
    rg[0].OffsetInDescriptorsFromTableStart = 0;
    rg[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV; rg[1].NumDescriptors = 2;
    rg[1].OffsetInDescriptorsFromTableStart = 2;
    D3D12_ROOT_PARAMETER rp[2] = {};
    rp[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    rp[0].Constants.Num32BitValues = 2;
    rp[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    rp[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    rp[1].DescriptorTable.NumDescriptorRanges = 2;
    rp[1].DescriptorTable.pDescriptorRanges = rg;
    rp[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    D3D12_ROOT_SIGNATURE_DESC rd = {};
    rd.NumParameters = 2; rd.pParameters = rp;
    ID3DBlob *sig = nullptr, *err = nullptr;
    HRESULT hr = D3D12SerializeRootSignature(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &sig, &err);
    release(err);
    if (SUCCEEDED(hr))
        hr = s_dev->CreateRootSignature(0, sig->GetBufferPointer(), sig->GetBufferSize(),
                                        __uuidof(ID3D12RootSignature), (void**)&s_rs);
    release(sig);
    if (FAILED(hr)) { set_reason(reason, cap, "FSR copy root signature failed"); return false; }

    const char* entries[3] = { "cs_in", "cs_in_dep", "cs_out" };
    ID3D12PipelineState** out[3] = { &s_pso_in, &s_pso_in_dep, &s_pso_out };
    for (int i = 0; i < 3; i++) {
        ID3DBlob *cs = nullptr;
        hr = D3DCompile(kCs, sizeof(kCs) - 1, "pt5-fsr-copy", nullptr, nullptr, entries[i], "cs_5_0",
                        D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &cs, &err);
        if (err) { fprintf(stderr, "[fsr] %s: %s\n", entries[i], (const char*)err->GetBufferPointer()); release(err); }
        if (SUCCEEDED(hr)) {
            D3D12_COMPUTE_PIPELINE_STATE_DESC pd = {};
            pd.pRootSignature = s_rs;
            pd.CS.pShaderBytecode = cs->GetBufferPointer();
            pd.CS.BytecodeLength = cs->GetBufferSize();
            hr = s_dev->CreateComputePipelineState(&pd, __uuidof(ID3D12PipelineState), (void**)out[i]);
        }
        release(cs);
        if (FAILED(hr)) { set_reason(reason, cap, "FSR copy shader failed"); return false; }
    }
    D3D12_DESCRIPTOR_HEAP_DESC hd = {};
    hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    hd.NumDescriptors = kRingSets * 2 * kSetSize;
    hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    if (FAILED(s_dev->CreateDescriptorHeap(&hd, __uuidof(ID3D12DescriptorHeap), (void**)&s_heap))) {
        set_reason(reason, cap, "FSR descriptor heap failed");
        return false;
    }
    s_inc = s_dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    return true;
}

static ID3D12Resource* make_tex(uint32_t w, uint32_t h, DXGI_FORMAT fmt)
{
    D3D12_HEAP_PROPERTIES hp = {}; hp.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC td = {};
    td.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    td.Width = w; td.Height = h; td.DepthOrArraySize = 1; td.MipLevels = 1;
    td.Format = fmt; td.SampleDesc.Count = 1;
    td.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    ID3D12Resource* r = nullptr;
    if (FAILED(s_dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &td, D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                                              nullptr, __uuidof(ID3D12Resource), (void**)&r)))
        return nullptr;
    return r;
}

/* SRV format for a resource the renderer hands over (typeless depth copies). */
static DXGI_FORMAT srv_format(DXGI_FORMAT f)
{
    switch (f) {
    case DXGI_FORMAT_R24G8_TYPELESS: case DXGI_FORMAT_D24_UNORM_S8_UINT: return DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
    case DXGI_FORMAT_R32_TYPELESS: case DXGI_FORMAT_D32_FLOAT:           return DXGI_FORMAT_R32_FLOAT;
    case DXGI_FORMAT_R32G8X24_TYPELESS: case DXGI_FORMAT_D32_FLOAT_S8X24_UINT: return DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS;
    case DXGI_FORMAT_R16_TYPELESS: case DXGI_FORMAT_D16_UNORM:           return DXGI_FORMAT_R16_UNORM;
    case DXGI_FORMAT_R16G16B16A16_TYPELESS: return DXGI_FORMAT_R16G16B16A16_UNORM;
    case DXGI_FORMAT_R8G8B8A8_TYPELESS:     return DXGI_FORMAT_R8G8B8A8_UNORM;
    case DXGI_FORMAT_B8G8R8A8_TYPELESS:     return DXGI_FORMAT_B8G8R8A8_UNORM;
    default: return f;
    }
}

static DXGI_FORMAT uav_format(DXGI_FORMAT f)
{
    switch (f) {
    case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB: return DXGI_FORMAT_R8G8B8A8_UNORM;
    case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB: return DXGI_FORMAT_B8G8R8A8_UNORM;
    default: return srv_format(f);
    }
}

/* Writes a set of t0, t1, u0, u1 and returns its GPU handle. Null entries get
 * null descriptors of the shader's types. */
static D3D12_GPU_DESCRIPTOR_HANDLE write_set(ID3D12Resource* t0, ID3D12Resource* t1,
                                             ID3D12Resource* u0, ID3D12Resource* u1)
{
    const uint32_t base = (s_ring++ % (kRingSets * 2)) * kSetSize;
    D3D12_CPU_DESCRIPTOR_HANDLE c = s_heap->GetCPUDescriptorHandleForHeapStart();
    D3D12_GPU_DESCRIPTOR_HANDLE g = s_heap->GetGPUDescriptorHandleForHeapStart();
    c.ptr += (SIZE_T)base * s_inc; g.ptr += (UINT64)base * s_inc;
    ID3D12Resource* srv[2] = { t0, t1 };
    for (int i = 0; i < 2; i++) {
        D3D12_SHADER_RESOURCE_VIEW_DESC sv = {};
        sv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        sv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        sv.Texture2D.MipLevels = 1;
        sv.Format = srv[i] ? srv_format(srv[i]->GetDesc().Format) : (i ? DXGI_FORMAT_R32_FLOAT : DXGI_FORMAT_R16G16B16A16_FLOAT);
        D3D12_CPU_DESCRIPTOR_HANDLE h = c; h.ptr += (SIZE_T)i * s_inc;
        s_dev->CreateShaderResourceView(srv[i], &sv, h);
    }
    ID3D12Resource* uav[2] = { u0, u1 };
    for (int i = 0; i < 2; i++) {
        D3D12_UNORDERED_ACCESS_VIEW_DESC uv = {};
        uv.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
        uv.Format = uav[i] ? uav_format(uav[i]->GetDesc().Format) : (i ? DXGI_FORMAT_R32_FLOAT : DXGI_FORMAT_R16G16B16A16_FLOAT);
        D3D12_CPU_DESCRIPTOR_HANDLE h = c; h.ptr += (SIZE_T)(2 + i) * s_inc;
        s_dev->CreateUnorderedAccessView(uav[i], nullptr, &uv, h);
    }
    return g;
}

static void run_copy(ID3D12GraphicsCommandList* cl, ID3D12PipelineState* pso, D3D12_GPU_DESCRIPTOR_HANDLE set,
                     uint32_t w, uint32_t h)
{
    ID3D12DescriptorHeap* heaps[1] = { s_heap };
    cl->SetDescriptorHeaps(1, heaps);
    cl->SetComputeRootSignature(s_rs);
    cl->SetPipelineState(pso);
    const uint32_t k[2] = { w, h };
    cl->SetComputeRoot32BitConstants(0, 2, k, 0);
    cl->SetComputeRootDescriptorTable(1, set);
    cl->Dispatch((w + 7) / 8, (h + 7) / 8, 1);
}

static void barrier(ID3D12GraphicsCommandList* cl, ID3D12Resource* r, D3D12_RESOURCE_STATES a, D3D12_RESOURCE_STATES b,
                    ID3D12Resource* r2 = nullptr)
{
    D3D12_RESOURCE_BARRIER br[2] = {};
    for (int i = 0; i < 2; i++) {
        br[i].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        br[i].Transition.pResource = i ? r2 : r;
        br[i].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        br[i].Transition.StateBefore = a;
        br[i].Transition.StateAfter = b;
    }
    cl->ResourceBarrier(r2 ? 2 : 1, br);
}

PT5_EXPORT uint32_t pt5_upscale_abi_version(void)
{
    return PT5_UPSCALE_ABI_VERSION;
}

PT5_EXPORT void pt5_upscale_shutdown(void* d3d12_device);

PT5_EXPORT int pt5_upscale_init(void* d3d12_device, const wchar_t* data_dir, const wchar_t* dll_dir,
                                char* reason_out, size_t reason_cap)
{
    (void)data_dir;
    if (s_inited) return 1;
    if (!d3d12_device) { set_reason(reason_out, reason_cap, "Null D3D12 device"); return 0; }
    s_dev = (ID3D12Device*)d3d12_device;
    wchar_t path[MAX_PATH * 2];
    _snwprintf(path, MAX_PATH * 2 - 1, L"%s\\amd_fidelityfx_dx12.dll", dll_dir ? dll_dir : L".");
    path[MAX_PATH * 2 - 1] = L'\0';
    s_mod = LoadLibraryW(path);
    if (!s_mod) { s_dev = nullptr; set_reason(reason_out, reason_cap, "amd_fidelityfx_dx12.dll not found"); return 0; }
    ffxLoadFunctions(&s_ffx, s_mod);
    if (!s_ffx.CreateContext || !s_ffx.DestroyContext || !s_ffx.Configure || !s_ffx.Query || !s_ffx.Dispatch) {
        set_reason(reason_out, reason_cap, "amd_fidelityfx_dx12.dll lacks the FidelityFX API exports");
        FreeLibrary(s_mod); s_mod = nullptr; s_dev = nullptr;
        return 0;
    }
    if (!make_pipelines(reason_out, reason_cap)) {
        pt5_upscale_shutdown(d3d12_device);
        return 0;
    }
    s_inited = true;
    return 1;
}

PT5_EXPORT int pt5_upscale_optimal(uint32_t out_w, uint32_t out_h, int32_t mode,
                                   uint32_t* render_w, uint32_t* render_h)
{
    const float s = mode_scale(mode);
    if (render_w) *render_w = (uint32_t)((float)out_w * s + 0.5f) & ~1u;
    if (render_h) *render_h = (uint32_t)((float)out_h * s + 0.5f) & ~1u;
    return 1;
}

PT5_EXPORT void pt5_upscale_destroy_feature(void)
{
    if (s_ctx) { s_ffx.DestroyContext(&s_ctx, nullptr); s_ctx = nullptr; }
    release(s_col); release(s_dep); release(s_out);
}

PT5_EXPORT int pt5_upscale_create(void* d3d12_cmd_list, const Pt5UpscaleCreate* cfg,
                                  char* reason_out, size_t reason_cap)
{
    (void)d3d12_cmd_list;
    if (!s_inited) { set_reason(reason_out, reason_cap, "FSR plug-in not initialised"); return 0; }
    if (!cfg || cfg->struct_size < sizeof(Pt5UpscaleCreate)) {
        set_reason(reason_out, reason_cap, "ABI struct_size mismatch");
        return 0;
    }
    /* The renderer drained the GPU before asking for a new feature. */
    pt5_upscale_destroy_feature();

    const char* ec = getenv("RSX_FSR_COLOR");
    uint32_t flags = 0;
    s_disp_flags = 0;
    if (ec && *ec ? !_stricmp(ec, "hdr") : cfg->is_hdr == 2) flags |= FFX_UPSCALE_ENABLE_HIGH_DYNAMIC_RANGE;
    else if (ec && !_stricmp(ec, "srgb")) { flags |= FFX_UPSCALE_ENABLE_NON_LINEAR_COLORSPACE;
                                            s_disp_flags |= FFX_UPSCALE_FLAG_NON_LINEAR_COLOR_SRGB; }
    if (cfg->depth_inverted) flags |= FFX_UPSCALE_ENABLE_DEPTH_INVERTED;
    if (!cfg->mv_low_res) flags |= FFX_UPSCALE_ENABLE_DISPLAY_RESOLUTION_MOTION_VECTORS;
    const char* ed = getenv("RSX_FSR_DEBUG");
    if (ed && ed[0] == '1') flags |= FFX_UPSCALE_ENABLE_DEBUG_CHECKING;
    const char* edirect = getenv("RSX_FSR_DIRECT");
    s_direct = !(edirect && edirect[0] == '0');
    const char* es = getenv("RSX_FSR_SHARPNESS");
    s_sharp = es ? (float)atof(es) : 0.0f;
    if (s_sharp < 0.0f) s_sharp = 0.0f;
    if (s_sharp > 1.0f) s_sharp = 1.0f;

    ffxCreateBackendDX12Desc be = {};
    be.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_DX12;
    be.device = s_dev;
    ffxCreateContextDescUpscale cd = {};
    cd.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE;
    cd.header.pNext = &be.header;
    cd.flags = flags;
    cd.maxRenderSize.width = cfg->in_w;  cd.maxRenderSize.height = cfg->in_h;
    cd.maxUpscaleSize.width = cfg->out_w; cd.maxUpscaleSize.height = cfg->out_h;
    cd.fpMessage = ffx_message;
    ffxReturnCode_t rc = s_ffx.CreateContext(&s_ctx, &cd.header, nullptr);
    if (rc != FFX_API_RETURN_OK || !s_ctx) {
        char buf[96];
        snprintf(buf, sizeof buf, "ffxCreateContext (upscale) failed: %u", (unsigned)rc);
        set_reason(reason_out, reason_cap, buf);
        s_ctx = nullptr;
        return 0;
    }
    s_dep = make_tex(cfg->in_w, cfg->in_h, DXGI_FORMAT_R32_FLOAT);
    if (!s_direct) {
        s_col = make_tex(cfg->in_w, cfg->in_h, DXGI_FORMAT_R16G16B16A16_FLOAT);
        s_out = make_tex(cfg->out_w, cfg->out_h, DXGI_FORMAT_R16G16B16A16_FLOAT);
    }
    if (!s_dep || (!s_direct && (!s_col || !s_out))) {
        pt5_upscale_destroy_feature();
        set_reason(reason_out, reason_cap, "FSR intermediate textures failed");
        return 0;
    }
    s_in_w = cfg->in_w; s_in_h = cfg->in_h; s_out_w = cfg->out_w; s_out_h = cfg->out_h;

    ffxQueryGetProviderVersion pv = {};
    pv.header.type = FFX_API_QUERY_DESC_TYPE_GET_PROVIDER_VERSION;
    s_ffx.Query(&s_ctx, &pv.header);
    fprintf(stderr, "[fsr] context ready: %ux%u -> %ux%u, %s, flags 0x%X, sharpness %.2f\n",
            cfg->in_w, cfg->in_h, cfg->out_w, cfg->out_h, pv.versionName ? pv.versionName : "unknown version",
            (unsigned)flags, (double)s_sharp);
    return 1;
}

PT5_EXPORT int pt5_upscale_eval(void* d3d12_cmd_list, const Pt5UpscaleEval* ev,
                                char* reason_out, size_t reason_cap)
{
    if (!s_ctx || !s_dep) { set_reason(reason_out, reason_cap, "FSR context not created"); return 0; }
    if (!ev || ev->struct_size < offsetof(Pt5UpscaleEval, frame_dt_ms) + sizeof(float) ||
        !ev->color || !ev->depth || !ev->mv || !ev->output || !d3d12_cmd_list) {
        set_reason(reason_out, reason_cap, "FSR eval: missing input");
        return 0;
    }
    ID3D12GraphicsCommandList* cl = (ID3D12GraphicsCommandList*)d3d12_cmd_list;
    const uint32_t rw = ev->render_w ? ev->render_w : s_in_w, rh = ev->render_h ? ev->render_h : s_in_h;
    ID3D12Resource* in_col_res = (ID3D12Resource*)ev->color;
    ID3D12Resource* in_dep_res = (ID3D12Resource*)ev->depth;
    ID3D12Resource* out_res    = (ID3D12Resource*)ev->output;

    const bool direct_col = s_direct && is_ffx_native_color(in_col_res->GetDesc().Format);
    const bool direct_out = s_direct && is_ffx_native_color(out_res->GetDesc().Format);
    if (!direct_col && !s_col) {
        s_col = make_tex(s_in_w, s_in_h, DXGI_FORMAT_R16G16B16A16_FLOAT);
        if (!s_col) { set_reason(reason_out, reason_cap, "FSR color intermediate failed"); return 0; }
    }
    if (!direct_out && !s_out) {
        s_out = make_tex(s_out_w, s_out_h, DXGI_FORMAT_R16G16B16A16_FLOAT);
        if (!s_out) { set_reason(reason_out, reason_cap, "FSR output intermediate failed"); return 0; }
    }

    /* 1. Convert colour (only if UNORM16) and depth into FSR's formats. */
    if (direct_col) {
        run_copy(cl, s_pso_in_dep, write_set(nullptr, in_dep_res, nullptr, s_dep), rw, rh);
        barrier(cl, s_dep, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    } else {
        run_copy(cl, s_pso_in, write_set(in_col_res, in_dep_res, s_col, s_dep), rw, rh);
        barrier(cl, s_col, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, s_dep);
    }

    /* 2. FSR. */
    ID3D12Resource* fsr_col = direct_col ? in_col_res : s_col;
    ID3D12Resource* fsr_out = direct_out ? out_res : s_out;
    ffxDispatchDescUpscale d = {};
    d.header.type = FFX_API_DISPATCH_DESC_TYPE_UPSCALE;
    d.commandList = cl;
    d.color = ffxApiGetResourceDX12(fsr_col, FFX_API_RESOURCE_STATE_COMPUTE_READ);
    d.depth = ffxApiGetResourceDX12(s_dep, FFX_API_RESOURCE_STATE_COMPUTE_READ);
    d.motionVectors = ffxApiGetResourceDX12((ID3D12Resource*)ev->mv, FFX_API_RESOURCE_STATE_COMPUTE_READ);
    d.output = ffxApiGetResourceDX12(fsr_out, FFX_API_RESOURCE_STATE_UNORDERED_ACCESS);
    if (ev->struct_size >= sizeof(Pt5UpscaleEval) && ev->mask)
        d.reactive = ffxApiGetResourceDX12((ID3D12Resource*)ev->mask, FFX_API_RESOURCE_STATE_COMPUTE_READ);
    d.jitterOffset.x = ev->jitter_x;
    d.jitterOffset.y = ev->jitter_y;
    d.motionVectorScale.x = ev->mv_scale_x;
    d.motionVectorScale.y = ev->mv_scale_y;
    d.renderSize.width = rw; d.renderSize.height = rh;
    d.upscaleSize.width = s_out_w; d.upscaleSize.height = s_out_h;
    d.enableSharpening = s_sharp > 0.0f;
    d.sharpness = s_sharp;
    d.frameTimeDelta = ev->frame_dt_ms > 0.0f ? ev->frame_dt_ms : 16.667f;
    d.preExposure = 1.0f;
    d.reset = ev->reset != 0;
    d.cameraNear = 0.1f; d.cameraFar = 10000.0f; d.cameraFovAngleVertical = 1.0f;
    if (ev->struct_size >= offsetof(Pt5UpscaleEval, mask) && ev->has_camera &&
        ev->cam_near > 0.0f && ev->cam_far > ev->cam_near && ev->cam_fov_v > 0.0f) {
        d.cameraNear = ev->cam_near; d.cameraFar = ev->cam_far; d.cameraFovAngleVertical = ev->cam_fov_v;
    }
    d.viewSpaceToMetersFactor = 1.0f;
    d.flags = s_disp_flags;
    ffxReturnCode_t rc = s_ffx.Dispatch(&s_ctx, &d.header);

    if (direct_col)
        barrier(cl, s_dep, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    else
        barrier(cl, s_col, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, s_dep);
    if (rc != FFX_API_RETURN_OK) {
        char buf[64];
        snprintf(buf, sizeof buf, "ffxDispatch (upscale) failed: %u", (unsigned)rc);
        set_reason(reason_out, reason_cap, buf);
        return 0;
    }

    /* 3. Copy FSR's output only if the renderer's output wasn't FFX-native. */
    if (!direct_out) {
        barrier(cl, s_out, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        run_copy(cl, s_pso_out, write_set(s_out, nullptr, out_res, nullptr), s_out_w, s_out_h);
        barrier(cl, s_out, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    }
    if (!s_evals++)
        fprintf(stderr, "[fsr] first eval: render %ux%u -> %ux%u, direct_col=%d direct_out=%d, jitter (%.3f, %.3f), camera near %.3f far %.1f fov %.3f\n",
                rw, rh, s_out_w, s_out_h, direct_col ? 1 : 0, direct_out ? 1 : 0,
                (double)d.jitterOffset.x, (double)d.jitterOffset.y,
                (double)d.cameraNear, (double)d.cameraFar, (double)d.cameraFovAngleVertical);
    return 1;
}

/* ---- Frame generation ---- */

PT5_EXPORT int pt5_fg_caps(Pt5FgCaps* caps)
{
    if (!caps || caps->struct_size < sizeof(Pt5FgCaps)) return 0;
    caps->needs_driver = 0; caps->min_driver_major = caps->min_driver_minor = 0;
    caps->max_generated = 1;                       /* FSR 3.1 makes one frame between two */
    caps->available = s_inited ? 1 : 0;
    snprintf(caps->message, sizeof caps->message, "%s", s_inited ? "AMD FSR 3.1 Frame Generation" : "FSR plug-in not initialised");
    return 1;
}

PT5_EXPORT void pt5_fg_destroy(void)
{
    if (s_fg_ctx) { s_ffx.DestroyContext(&s_fg_ctx, nullptr); s_fg_ctx = nullptr; }
}

PT5_EXPORT int pt5_fg_create(void* d3d12_cmd_list, const Pt5FgCreate* cfg, char* reason_out, size_t reason_cap)
{
    (void)d3d12_cmd_list;
    if (!s_inited) { set_reason(reason_out, reason_cap, "FSR plug-in not initialised"); return 0; }
    if (!cfg || cfg->struct_size < sizeof(Pt5FgCreate)) { set_reason(reason_out, reason_cap, "ABI struct_size mismatch"); return 0; }
    pt5_fg_destroy();                              /* the renderer drained the GPU before */
    ffxCreateBackendDX12Desc be = {};
    be.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_DX12;
    be.device = s_dev;
    ffxCreateContextDescFrameGeneration cd = {};
    cd.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION;
    cd.header.pNext = &be.header;
    if (cfg->is_hdr) cd.flags |= FFX_FRAMEGENERATION_ENABLE_HIGH_DYNAMIC_RANGE;
    if (cfg->depth_inverted) cd.flags |= FFX_FRAMEGENERATION_ENABLE_DEPTH_INVERTED;
    const char* ed = getenv("RSX_FSR_DEBUG");
    if (ed && ed[0] == '1') cd.flags |= FFX_FRAMEGENERATION_ENABLE_DEBUG_CHECKING;
    cd.displaySize.width = cfg->out_w;      cd.displaySize.height = cfg->out_h;
    cd.maxRenderSize.width = cfg->render_w; cd.maxRenderSize.height = cfg->render_h;
    cd.backBufferFormat = cfg->is_hdr ? FFX_API_SURFACE_FORMAT_R10G10B10A2_UNORM : FFX_API_SURFACE_FORMAT_R8G8B8A8_UNORM;
    s_fg_hdr = cfg->is_hdr != 0;
    ffxReturnCode_t rc = s_ffx.CreateContext(&s_fg_ctx, &cd.header, nullptr);
    if (rc != FFX_API_RETURN_OK || !s_fg_ctx) {
        char buf[96];
        snprintf(buf, sizeof buf, "ffxCreateContext (frame generation) failed: %u", (unsigned)rc);
        set_reason(reason_out, reason_cap, buf);
        s_fg_ctx = nullptr;
        return 0;
    }
    const char* ev = getenv("RSX_FSR_FG_VIEW");
    s_fg_flags = FFX_FRAMEGENERATION_FLAG_NO_SWAPCHAIN_CONTEXT_NOTIFY;
    if (ev && ev[0] == '1') s_fg_flags |= FFX_FRAMEGENERATION_FLAG_DRAW_DEBUG_TEAR_LINES;
    if (ev && ev[0] == '2') s_fg_flags |= FFX_FRAMEGENERATION_FLAG_DRAW_DEBUG_VIEW;
    ffxQueryGetProviderVersion pv = {};
    pv.header.type = FFX_API_QUERY_DESC_TYPE_GET_PROVIDER_VERSION;
    s_ffx.Query(&s_fg_ctx, &pv.header);
    fprintf(stderr, "[fsr] frame generation context ready: %ux%u (render %ux%u), %s\n", cfg->out_w, cfg->out_h,
            cfg->render_w, cfg->render_h, pv.versionName ? pv.versionName : "unknown version");
    return 1;
}

PT5_EXPORT int pt5_fg_eval(void* d3d12_cmd_list, const Pt5FgEval* ev, char* reason_out, size_t reason_cap)
{
    if (!s_fg_ctx) { set_reason(reason_out, reason_cap, "FSR frame generation context not created"); return 0; }
    if (!ev || ev->struct_size < sizeof(Pt5FgEval) || !d3d12_cmd_list || !ev->color || !ev->depth || !ev->mv || !ev->output[0]) {
        set_reason(reason_out, reason_cap, "FSR frame generation: missing input");
        return 0;
    }
    ffxReturnCode_t rc;
    const char* step = "configure";
    /* The camera of a real 3D view, else plain values: FFX refuses none. */
    const bool cam = ev->has_camera && ev->cam_near > 0.0f && ev->cam_far > ev->cam_near && ev->cam_fov > 0.0f;

    ffxConfigureDescFrameGeneration cf = {};
    cf.header.type = FFX_API_CONFIGURE_DESC_TYPE_FRAMEGENERATION;
    cf.frameGenerationEnabled = true;
    cf.flags = s_fg_flags;
    cf.frameID = ev->frame_id;
    cf.generationRect.width = (int32_t)ev->out_w; cf.generationRect.height = (int32_t)ev->out_h;
    if (ev->hudless)
        cf.HUDLessColor = ffxApiGetResourceDX12((ID3D12Resource*)ev->hudless, FFX_API_RESOURCE_STATE_COMPUTE_READ);
    rc = s_ffx.Configure(&s_fg_ctx, &cf.header);

    if (rc == FFX_API_RETURN_OK) {
        step = "prepare";
        ffxDispatchDescFrameGenerationPrepareCameraInfo ci = {};
        ci.header.type = FFX_API_DISPATCH_DESC_TYPE_FRAMEGENERATION_PREPARE_CAMERAINFO;
        ffxDispatchDescFrameGenerationPrepare p = {};
        p.header.type = FFX_API_DISPATCH_DESC_TYPE_FRAMEGENERATION_PREPARE;
        p.frameID = ev->frame_id;
        p.commandList = d3d12_cmd_list;
        p.renderSize.width = ev->render_w; p.renderSize.height = ev->render_h;
        /* The renderer gives clip space here and render pixels to the upscaler. */
        p.jitterOffset.x = ev->jitter_x * 0.5f * (float)ev->render_w;
        p.jitterOffset.y = -ev->jitter_y * 0.5f * (float)ev->render_h;
        /* Its scale turns pixels into 0..1 for DLSS-G; FFX divides by the render size itself. */
        p.motionVectorScale.x = ev->mv_scale_x * (float)ev->render_w;
        p.motionVectorScale.y = ev->mv_scale_y * (float)ev->render_h;
        p.frameTimeDelta = ev->frame_dt_ms > 0.0f ? ev->frame_dt_ms : 16.667f;
        p.cameraNear = cam ? ev->cam_near : 0.1f;
        p.cameraFar = cam ? ev->cam_far : 10000.0f;
        p.cameraFovAngleVertical = cam ? ev->cam_fov : 1.0f;
        p.viewSpaceToMetersFactor = 1.0f;
        p.depth = ffxApiGetResourceDX12((ID3D12Resource*)ev->depth, FFX_API_RESOURCE_STATE_COMPUTE_READ);
        p.motionVectors = ffxApiGetResourceDX12((ID3D12Resource*)ev->mv, FFX_API_RESOURCE_STATE_COMPUTE_READ);
        if (cam) {
            memcpy(ci.cameraPosition, ev->cam_pos, sizeof ci.cameraPosition);
            memcpy(ci.cameraUp, ev->cam_up, sizeof ci.cameraUp);
            memcpy(ci.cameraRight, ev->cam_right, sizeof ci.cameraRight);
            memcpy(ci.cameraForward, ev->cam_fwd, sizeof ci.cameraForward);
            p.header.pNext = &ci.header;
        }
        rc = s_ffx.Dispatch(&s_fg_ctx, &p.header);
    }
    if (rc == FFX_API_RETURN_OK) {
        step = "generate";
        ffxDispatchDescFrameGeneration g = {};
        g.header.type = FFX_API_DISPATCH_DESC_TYPE_FRAMEGENERATION;
        g.commandList = d3d12_cmd_list;
        g.presentColor = ffxApiGetResourceDX12((ID3D12Resource*)ev->color, FFX_API_RESOURCE_STATE_COMPUTE_READ);
        g.outputs[0] = ffxApiGetResourceDX12((ID3D12Resource*)ev->output[0], FFX_API_RESOURCE_STATE_UNORDERED_ACCESS);
        g.numGeneratedFrames = 1;
        g.reset = ev->reset != 0;
        g.backbufferTransferFunction = s_fg_hdr ? FFX_API_BACKBUFFER_TRANSFER_FUNCTION_PQ : FFX_API_BACKBUFFER_TRANSFER_FUNCTION_SRGB;
        g.minMaxLuminance[0] = 0.0f; g.minMaxLuminance[1] = s_fg_hdr ? 1000.0f : 200.0f;
        g.generationRect = cf.generationRect;
        g.frameID = ev->frame_id;
        rc = s_ffx.Dispatch(&s_fg_ctx, &g.header);
    }
    if (rc != FFX_API_RETURN_OK) {
        char buf[96];
        snprintf(buf, sizeof buf, "FSR frame generation (%s) failed: %u", step, (unsigned)rc);
        set_reason(reason_out, reason_cap, buf);
        return 0;
    }
    if (!s_fg_evals++)
        fprintf(stderr, "[fsr] first generated frame: camera %d, HUD-free picture %d, jitter (%.3f, %.3f)\n", cam ? 1 : 0,
                ev->hudless ? 1 : 0, (double)(ev->jitter_x * 0.5f * (float)ev->render_w), (double)(-ev->jitter_y * 0.5f * (float)ev->render_h));
    return 1;
}

PT5_EXPORT void pt5_upscale_shutdown(void* d3d12_device)
{
    (void)d3d12_device;
    pt5_fg_destroy();
    pt5_upscale_destroy_feature();
    release(s_pso_in); release(s_pso_in_dep); release(s_pso_out); release(s_rs); release(s_heap);
    if (s_mod) { FreeLibrary(s_mod); s_mod = nullptr; }
    s_dev = nullptr;
    s_inited = false;
}
