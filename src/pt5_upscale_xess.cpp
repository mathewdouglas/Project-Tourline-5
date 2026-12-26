/*
 * Project Tourline 5 — Intel XeSS D3D12 Plug-in (pt5_upscale_xess.dll)
 *
 * Implements the pure-C ABI in rsx_upscale_plugin.h (the same v1 exports as
 * pt5_upscale_dlss.dll and pt5_upscale_fsr.dll) on top of Intel's XeSS D3D12
 * API (XeSS SDK v3.0.2; Intel's signed libxess.dll loaded dynamically at run
 * time via LoadLibraryW, so this DLL has no link-time dependency on it).
 *
 * Uses the exact same renderer inputs, render scales (1.0 / 1/1.5 / 0.58 /
 * 0.50 / 1/3.0), texture LOD bias, Halton jitter, depth copy, and motion
 * vectors (s_mv_tex, R16G16_FLOAT, prev - curr in render pixels, jitter
 * removed) as DLSS and FSR — so switching between DLSS, FSR, and XeSS compiles
 * zero additional game shaders or pipeline keys and applies live.
 *
 * When the scene target is R16G16B16A16_UNORM (which XeSS kernels do not accept
 * directly on all drivers) or depth is typeless R24G8_TYPELESS, a small compute
 * pass converts colour to R16G16B16A16_FLOAT and depth to R32_FLOAT before
 * xessD3D12Execute. When the renderer allocates its output UAV as
 * R16G16B16A16_FLOAT (the default for FSR and XeSS), XeSS writes directly to it
 * with no output copy pass.
 *
 * Environment (read at feature creation):
 *   RSX_XESS_COLOR=ldr|hdr      colour range (default: hdr only with the port's HDR output)
 *   RSX_XESS_DIRECT=0           force legacy colour/output float copies
 *   RSX_XESS_DIRECT_DEPTH=1     pass R24G8_TYPELESS depth directly without R32 copy
 *   RSX_XESS_JITTER_SIGN=1|-1   jitter sign multiplier (default +1, matching DLSS/FSR)
 *   RSX_XESS_LEGACY_SCALE=0     use XeSS 1.3+ scale ratios instead of 1.0/1.5/1.7/2.0/3.0
 *   RSX_XESS_MASK=1             enable XESS_INIT_FLAG_RESPONSIVE_PIXEL_MASK (with zero fallback)
 *   RSX_XESS_DEBUG=1            verbose XeSS SDK logging to stderr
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

#define XESS_TYPES_ONLY
#include "xess/xess.h"
#undef XESS_TYPES_ONLY
#include "xess/xess_d3d12.h"
#include "rsx_upscale_plugin.h"

#define PT5_EXPORT extern "C" __declspec(dllexport)

static const uint32_t kRingSets = 16;   /* descriptor sets, one per eval, reused after 16 */
static const uint32_t kSetSize  = 4;    /* t0, t1, u0, u1 */

/* Dynamically resolved libxess.dll function pointers. */
typedef xess_result_t (*pfn_xessGetVersion)(xess_version_t*);
typedef xess_result_t (*pfn_xessD3D12CreateContext)(ID3D12Device*, xess_context_handle_t*);
typedef xess_result_t (*pfn_xessD3D12Init)(xess_context_handle_t, const xess_d3d12_init_params_t*);
typedef xess_result_t (*pfn_xessD3D12Execute)(xess_context_handle_t, ID3D12GraphicsCommandList*,
                                              const xess_d3d12_execute_params_t*);
typedef xess_result_t (*pfn_xessDestroyContext)(xess_context_handle_t);
typedef xess_result_t (*pfn_xessForceLegacyScaleFactors)(xess_context_handle_t, bool);
typedef xess_result_t (*pfn_xessGetOptimalInputResolution)(xess_context_handle_t, const xess_2d_t*,
                                                           xess_quality_settings_t,
                                                           xess_2d_t*, xess_2d_t*, xess_2d_t*);
typedef xess_result_t (*pfn_xessSetVelocityScale)(xess_context_handle_t, float, float);
typedef xess_result_t (*pfn_xessSetLoggingCallback)(xess_context_handle_t, xess_logging_level_t,
                                                    xess_app_log_callback_t);

struct XessFns {
    pfn_xessGetVersion                 GetVersion;
    pfn_xessD3D12CreateContext         D3D12CreateContext;
    pfn_xessD3D12Init                  D3D12Init;
    pfn_xessD3D12Execute               D3D12Execute;
    pfn_xessDestroyContext             DestroyContext;
    pfn_xessForceLegacyScaleFactors    ForceLegacyScaleFactors;
    pfn_xessGetOptimalInputResolution  GetOptimalInputResolution;
    pfn_xessSetVelocityScale           SetVelocityScale;
    pfn_xessSetLoggingCallback         SetLoggingCallback;
};

static bool                  s_inited       = false;
static bool                  s_feature_ok   = false;
static ID3D12Device*         s_dev          = nullptr;
static HMODULE               s_mod          = nullptr;
static XessFns               s_xess         = {};
static xess_context_handle_t s_ctx          = nullptr;
static ID3D12RootSignature*  s_rs           = nullptr;
static ID3D12PipelineState*  s_pso_in       = nullptr;
static ID3D12PipelineState*  s_pso_in_dep   = nullptr;
static ID3D12PipelineState*  s_pso_out      = nullptr;
static ID3D12PipelineState*  s_pso_zero     = nullptr;
static ID3D12DescriptorHeap* s_heap         = nullptr;
static UINT                  s_inc          = 0;
static uint32_t              s_ring         = 0;
static ID3D12Resource*       s_col          = nullptr;   /* R16G16B16A16_FLOAT, render size (lazy) */
static ID3D12Resource*       s_dep          = nullptr;   /* R32_FLOAT, render size (lazy) */
static ID3D12Resource*       s_out          = nullptr;   /* R16G16B16A16_FLOAT, output size (lazy) */
static ID3D12Resource*       s_zero_mask    = nullptr;   /* R8_UNORM zeroed fallback mask (lazy) */
static bool                  s_zero_cleared = false;
static uint32_t              s_in_w = 0, s_in_h = 0, s_out_w = 0, s_out_h = 0;
static int                   s_direct       = 1;
static int                   s_direct_depth = 0;
static int                   s_use_mask     = 0;
static float                 s_jit_sign     = 1.0f;
static float                 s_mv_sx        = 1.0f;
static float                 s_mv_sy        = 1.0f;
static uint64_t              s_evals        = 0;

static void set_reason(char* out, size_t cap, const char* msg)
{
    if (!out || cap == 0) return;
    snprintf(out, cap, "%s", msg ? msg : "");
}

static const char* xess_result_str(xess_result_t r)
{
    switch (r) {
    case XESS_RESULT_SUCCESS:                    return "SUCCESS";
    case XESS_RESULT_WARNING_OLD_DRIVER:         return "WARNING_OLD_DRIVER";
    case XESS_RESULT_ERROR_UNSUPPORTED_DEVICE:   return "UNSUPPORTED_DEVICE (requires SM 6.4 / DP4a)";
    case XESS_RESULT_ERROR_UNSUPPORTED_DRIVER:   return "UNSUPPORTED_DRIVER";
    case XESS_RESULT_ERROR_UNINITIALIZED:        return "UNINITIALIZED";
    case XESS_RESULT_ERROR_INVALID_ARGUMENT:     return "INVALID_ARGUMENT";
    case XESS_RESULT_ERROR_DEVICE_OUT_OF_MEMORY: return "DEVICE_OUT_OF_MEMORY";
    case XESS_RESULT_ERROR_DEVICE:               return "DEVICE_ERROR";
    case XESS_RESULT_ERROR_NOT_IMPLEMENTED:      return "NOT_IMPLEMENTED";
    case XESS_RESULT_ERROR_INVALID_CONTEXT:      return "INVALID_CONTEXT";
    case XESS_RESULT_ERROR_UNSUPPORTED:          return "UNSUPPORTED";
    case XESS_RESULT_ERROR_CANT_LOAD_LIBRARY:    return "CANT_LOAD_LIBRARY";
    case XESS_RESULT_ERROR_WRONG_CALL_ORDER:     return "WRONG_CALL_ORDER";
    default:                                     return "UNKNOWN";
    }
}

static void xess_log_cb(const char* msg, xess_logging_level_t lvl)
{
    const char* tag = lvl == XESS_LOGGING_LEVEL_ERROR   ? "error"
                    : lvl == XESS_LOGGING_LEVEL_WARNING ? "warning"
                    : lvl == XESS_LOGGING_LEVEL_INFO    ? "info" : "debug";
    fprintf(stderr, "[xess] sdk %s: %s\n", tag, msg ? msg : "");
}

template <class T> static void release(T*& p) { if (p) { p->Release(); p = nullptr; } }

/* The render scale per mode is the renderer's (shared by DLSS, FSR, and XeSS):
 * the texture LOD bias derived from it is part of the root signature and every
 * pipeline key, so keeping the exact same scales compiles zero new game shaders. */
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

static xess_quality_settings_t pick_quality(int32_t mode, uint32_t in_w, uint32_t in_h,
                                            uint32_t out_w, uint32_t out_h)
{
    xess_quality_settings_t q = XESS_QUALITY_SETTING_QUALITY;
    switch (mode) {
    case PT5_UPSCALE_DLAA:       q = XESS_QUALITY_SETTING_AA; break;
    case PT5_UPSCALE_QUALITY:    q = XESS_QUALITY_SETTING_QUALITY; break;
    case PT5_UPSCALE_BALANCED:   q = XESS_QUALITY_SETTING_BALANCED; break;
    case PT5_UPSCALE_PERF:       q = XESS_QUALITY_SETTING_PERFORMANCE; break;
    case PT5_UPSCALE_ULTRA_PERF: q = XESS_QUALITY_SETTING_ULTRA_PERFORMANCE; break;
    default: {
        const float ratio = out_w ? ((float)in_w / (float)out_w) : 1.0f;
        if (ratio >= 0.95f)      q = XESS_QUALITY_SETTING_AA;
        else if (ratio >= 0.72f) q = XESS_QUALITY_SETTING_ULTRA_QUALITY;
        else if (ratio >= 0.62f) q = XESS_QUALITY_SETTING_QUALITY;
        else if (ratio >= 0.54f) q = XESS_QUALITY_SETTING_BALANCED;
        else if (ratio >= 0.40f) q = XESS_QUALITY_SETTING_PERFORMANCE;
        else                     q = XESS_QUALITY_SETTING_ULTRA_PERFORMANCE;
        break;
    }
    }
    /* Verify the chosen quality setting's DRS [min, max] encloses (in_w, in_h);
     * if not (e.g. non-standard custom scale), pick one whose range does. */
    if (s_xess.GetOptimalInputResolution && s_ctx && out_w && out_h) {
        const xess_2d_t out_res = { out_w, out_h };
        xess_2d_t opt = {}, mn = {}, mx = {};
        if (s_xess.GetOptimalInputResolution(s_ctx, &out_res, q, &opt, &mn, &mx) == XESS_RESULT_SUCCESS &&
            in_w >= mn.x && in_w <= mx.x && in_h >= mn.y && in_h <= mx.y) {
            return q;
        }
        static const xess_quality_settings_t kAll[] = {
            XESS_QUALITY_SETTING_AA,
            XESS_QUALITY_SETTING_ULTRA_QUALITY_PLUS,
            XESS_QUALITY_SETTING_ULTRA_QUALITY,
            XESS_QUALITY_SETTING_QUALITY,
            XESS_QUALITY_SETTING_BALANCED,
            XESS_QUALITY_SETTING_PERFORMANCE,
            XESS_QUALITY_SETTING_ULTRA_PERFORMANCE,
        };
        for (xess_quality_settings_t cand : kAll) {
            if (s_xess.GetOptimalInputResolution(s_ctx, &out_res, cand, &opt, &mn, &mx) == XESS_RESULT_SUCCESS &&
                in_w >= mn.x && in_w <= mx.x && in_h >= mn.y && in_h <= mx.y) {
                return cand;
            }
        }
    }
    return q;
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
    "}\n"
    "[numthreads(8, 8, 1)] void cs_zero(uint3 id : SV_DispatchThreadID) {\n"
    "  if (id.x >= size.x || id.y >= size.y) return;\n"
    "  d_out[id.xy] = 0.0;\n"
    "}\n";

static bool is_xess_native_color(DXGI_FORMAT f)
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

static bool is_xess_native_depth(DXGI_FORMAT f)
{
    if (f == DXGI_FORMAT_R32_FLOAT || f == DXGI_FORMAT_R16_UNORM)
        return true;
    if (s_direct_depth && (f == DXGI_FORMAT_R24G8_TYPELESS || f == DXGI_FORMAT_R32_TYPELESS ||
                           f == DXGI_FORMAT_R24_UNORM_X8_TYPELESS))
        return true;
    return false;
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
    if (FAILED(hr)) { set_reason(reason, cap, "XeSS copy root signature failed"); return false; }

    const char* entries[4] = { "cs_in", "cs_in_dep", "cs_out", "cs_zero" };
    ID3D12PipelineState** out[4] = { &s_pso_in, &s_pso_in_dep, &s_pso_out, &s_pso_zero };
    for (int i = 0; i < 4; i++) {
        ID3DBlob* cs = nullptr;
        hr = D3DCompile(kCs, sizeof(kCs) - 1, "pt5-xess-copy", nullptr, nullptr, entries[i], "cs_5_0",
                        D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &cs, &err);
        if (err) { fprintf(stderr, "[xess] %s: %s\n", entries[i], (const char*)err->GetBufferPointer()); release(err); }
        if (SUCCEEDED(hr)) {
            D3D12_COMPUTE_PIPELINE_STATE_DESC pd = {};
            pd.pRootSignature = s_rs;
            pd.CS.pShaderBytecode = cs->GetBufferPointer();
            pd.CS.BytecodeLength = cs->GetBufferSize();
            hr = s_dev->CreateComputePipelineState(&pd, __uuidof(ID3D12PipelineState), (void**)out[i]);
        }
        release(cs);
        if (FAILED(hr)) { set_reason(reason, cap, "XeSS copy shader failed"); return false; }
    }
    D3D12_DESCRIPTOR_HEAP_DESC hd = {};
    hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    hd.NumDescriptors = kRingSets * 2 * kSetSize;
    hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    if (FAILED(s_dev->CreateDescriptorHeap(&hd, __uuidof(ID3D12DescriptorHeap), (void**)&s_heap))) {
        set_reason(reason, cap, "XeSS descriptor heap failed");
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

PT5_EXPORT void pt5_upscale_shutdown(void* d3d12_device);

PT5_EXPORT uint32_t pt5_upscale_abi_version(void)
{
    return PT5_UPSCALE_ABI_VERSION;
}

PT5_EXPORT int pt5_upscale_init(void* d3d12_device, const wchar_t* data_dir, const wchar_t* dll_dir,
                                char* reason_out, size_t reason_cap)
{
    (void)data_dir;
    if (s_inited) return 1;
    if (!d3d12_device) { set_reason(reason_out, reason_cap, "Null D3D12 device"); return 0; }
    s_dev = (ID3D12Device*)d3d12_device;

    wchar_t path[MAX_PATH * 2];
    _snwprintf(path, MAX_PATH * 2 - 1, L"%s\\libxess.dll", dll_dir ? dll_dir : L".");
    path[MAX_PATH * 2 - 1] = L'\0';
    s_mod = LoadLibraryW(path);
    if (!s_mod) s_mod = LoadLibraryW(L"libxess.dll");
    if (!s_mod) {
        s_dev = nullptr;
        set_reason(reason_out, reason_cap, "libxess.dll not found");
        return 0;
    }

    s_xess.GetVersion                = (pfn_xessGetVersion)GetProcAddress(s_mod, "xessGetVersion");
    s_xess.D3D12CreateContext        = (pfn_xessD3D12CreateContext)GetProcAddress(s_mod, "xessD3D12CreateContext");
    s_xess.D3D12Init                 = (pfn_xessD3D12Init)GetProcAddress(s_mod, "xessD3D12Init");
    s_xess.D3D12Execute              = (pfn_xessD3D12Execute)GetProcAddress(s_mod, "xessD3D12Execute");
    s_xess.DestroyContext            = (pfn_xessDestroyContext)GetProcAddress(s_mod, "xessDestroyContext");
    s_xess.ForceLegacyScaleFactors   = (pfn_xessForceLegacyScaleFactors)GetProcAddress(s_mod, "xessForceLegacyScaleFactors");
    s_xess.GetOptimalInputResolution = (pfn_xessGetOptimalInputResolution)GetProcAddress(s_mod, "xessGetOptimalInputResolution");
    s_xess.SetVelocityScale          = (pfn_xessSetVelocityScale)GetProcAddress(s_mod, "xessSetVelocityScale");
    s_xess.SetLoggingCallback        = (pfn_xessSetLoggingCallback)GetProcAddress(s_mod, "xessSetLoggingCallback");

    if (!s_xess.D3D12CreateContext || !s_xess.D3D12Init || !s_xess.D3D12Execute || !s_xess.DestroyContext) {
        set_reason(reason_out, reason_cap, "libxess.dll lacks required XeSS D3D12 exports");
        pt5_upscale_shutdown(d3d12_device);
        return 0;
    }

    xess_result_t rc = s_xess.D3D12CreateContext(s_dev, &s_ctx);
    if (rc < XESS_RESULT_SUCCESS || !s_ctx) {   /* above 0: warnings, such as an old driver */
        char buf[128];
        snprintf(buf, sizeof buf, "xessD3D12CreateContext failed: %s (%d)", xess_result_str(rc), (int)rc);
        set_reason(reason_out, reason_cap, buf);
        s_ctx = nullptr;
        pt5_upscale_shutdown(d3d12_device);
        return 0;
    }

    if (s_xess.SetLoggingCallback) {
        const char* ed = getenv("RSX_XESS_DEBUG");
        s_xess.SetLoggingCallback(s_ctx, (ed && ed[0] == '1') ? XESS_LOGGING_LEVEL_DEBUG : XESS_LOGGING_LEVEL_WARNING,
                                  xess_log_cb);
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
    s_feature_ok = false;
    s_zero_cleared = false;
    release(s_col);
    release(s_dep);
    release(s_out);
    release(s_zero_mask);
}

PT5_EXPORT int pt5_upscale_create(void* d3d12_cmd_list, const Pt5UpscaleCreate* cfg,
                                  char* reason_out, size_t reason_cap)
{
    (void)d3d12_cmd_list;
    if (!s_inited || !s_ctx) { set_reason(reason_out, reason_cap, "XeSS plug-in not initialised"); return 0; }
    if (!cfg || cfg->struct_size < sizeof(Pt5UpscaleCreate)) {
        set_reason(reason_out, reason_cap, "ABI struct_size mismatch");
        return 0;
    }
    /* The renderer drained the GPU before asking for a new feature. */
    pt5_upscale_destroy_feature();

    /* Match DLSS/FSR scale ratios (1.0/1.5/1.7/2.0/3.0) so every mode stays in
     * XeSS's DRS range with zero new game shader variants. */
    if (s_xess.ForceLegacyScaleFactors) {
        const char* eleg = getenv("RSX_XESS_LEGACY_SCALE");
        s_xess.ForceLegacyScaleFactors(s_ctx, !(eleg && eleg[0] == '0'));
    }

    const char* ec = getenv("RSX_XESS_COLOR");
    const bool is_hdr_mode = ec && *ec ? !_stricmp(ec, "hdr") : cfg->is_hdr == 2;
    uint32_t flags = XESS_INIT_FLAG_NONE;
    if (!is_hdr_mode) {
        flags |= XESS_INIT_FLAG_LDR_INPUT_COLOR;
    } else if (cfg->auto_exposure) {
        flags |= XESS_INIT_FLAG_ENABLE_AUTOEXPOSURE;
    }
    if (cfg->depth_inverted) flags |= XESS_INIT_FLAG_INVERTED_DEPTH;
    if (!cfg->mv_low_res)    flags |= XESS_INIT_FLAG_HIGH_RES_MV;

    const char* em = getenv("RSX_XESS_MASK");
    s_use_mask = (em && em[0] == '1') ? 1 : 0;
    if (s_use_mask) flags |= XESS_INIT_FLAG_RESPONSIVE_PIXEL_MASK;

    const char* edirect = getenv("RSX_XESS_DIRECT");
    s_direct = !(edirect && edirect[0] == '0');
    const char* edep = getenv("RSX_XESS_DIRECT_DEPTH");
    s_direct_depth = (edep && edep[0] == '1') ? 1 : 0;
    const char* ej = getenv("RSX_XESS_JITTER_SIGN");
    s_jit_sign = (ej && atoi(ej) < 0) ? -1.0f : 1.0f;

    const xess_quality_settings_t quality = pick_quality(cfg->mode, cfg->in_w, cfg->in_h, cfg->out_w, cfg->out_h);

    xess_d3d12_init_params_t params = {};
    params.outputResolution.x = cfg->out_w;
    params.outputResolution.y = cfg->out_h;
    params.qualitySetting     = quality;
    params.initFlags          = flags;

    xess_result_t rc = s_xess.D3D12Init(s_ctx, &params);
    if (rc < XESS_RESULT_SUCCESS) {
        char buf[128];
        snprintf(buf, sizeof buf, "xessD3D12Init failed: %s (%d)", xess_result_str(rc), (int)rc);
        set_reason(reason_out, reason_cap, buf);
        return 0;
    }

    s_mv_sx = 1.0f; s_mv_sy = 1.0f;
    if (s_xess.SetVelocityScale) s_xess.SetVelocityScale(s_ctx, s_mv_sx, s_mv_sy);

    if (!s_direct_depth) {
        s_dep = make_tex(cfg->in_w, cfg->in_h, DXGI_FORMAT_R32_FLOAT);
        if (!s_dep) {
            pt5_upscale_destroy_feature();
            set_reason(reason_out, reason_cap, "XeSS depth intermediate texture failed");
            return 0;
        }
    }
    if (!s_direct) {
        s_col = make_tex(cfg->in_w, cfg->in_h, DXGI_FORMAT_R16G16B16A16_FLOAT);
        s_out = make_tex(cfg->out_w, cfg->out_h, DXGI_FORMAT_R16G16B16A16_FLOAT);
        if (!s_col || !s_out) {
            pt5_upscale_destroy_feature();
            set_reason(reason_out, reason_cap, "XeSS colour intermediate textures failed");
            return 0;
        }
    }
    if (s_use_mask) {
        s_zero_mask = make_tex(cfg->in_w, cfg->in_h, DXGI_FORMAT_R8_UNORM);
        if (!s_zero_mask) {
            pt5_upscale_destroy_feature();
            set_reason(reason_out, reason_cap, "XeSS fallback mask texture failed");
            return 0;
        }
        s_zero_cleared = false;
    }

    s_in_w = cfg->in_w; s_in_h = cfg->in_h;
    s_out_w = cfg->out_w; s_out_h = cfg->out_h;
    s_feature_ok = true;

    xess_version_t ver = {};
    if (s_xess.GetVersion) s_xess.GetVersion(&ver);
    fprintf(stderr, "[xess] context ready: %ux%u -> %ux%u, SDK %u.%u.%u, quality %d, flags 0x%X, jit_sign %.0f\n",
            cfg->in_w, cfg->in_h, cfg->out_w, cfg->out_h,
            (unsigned)ver.major, (unsigned)ver.minor, (unsigned)ver.patch,
            (int)quality, (unsigned)flags, (double)s_jit_sign);
    return 1;
}

PT5_EXPORT int pt5_upscale_eval(void* d3d12_cmd_list, const Pt5UpscaleEval* ev,
                                char* reason_out, size_t reason_cap)
{
    if (!s_feature_ok || !s_ctx) { set_reason(reason_out, reason_cap, "XeSS context not created"); return 0; }
    if (!ev || ev->struct_size < offsetof(Pt5UpscaleEval, frame_dt_ms) + sizeof(float) ||
        !ev->color || !ev->depth || !ev->mv || !ev->output || !d3d12_cmd_list) {
        set_reason(reason_out, reason_cap, "XeSS eval: missing input");
        return 0;
    }
    ID3D12GraphicsCommandList* cl = (ID3D12GraphicsCommandList*)d3d12_cmd_list;
    const uint32_t rw = ev->render_w ? ev->render_w : s_in_w;
    const uint32_t rh = ev->render_h ? ev->render_h : s_in_h;
    ID3D12Resource* in_col_res = (ID3D12Resource*)ev->color;
    ID3D12Resource* in_dep_res = (ID3D12Resource*)ev->depth;
    ID3D12Resource* out_res    = (ID3D12Resource*)ev->output;

    const bool direct_col = s_direct && is_xess_native_color(in_col_res->GetDesc().Format);
    const bool direct_dep = is_xess_native_depth(in_dep_res->GetDesc().Format);
    const bool direct_out = s_direct && is_xess_native_color(out_res->GetDesc().Format);

    if (!direct_col && !s_col) {
        s_col = make_tex(s_in_w, s_in_h, DXGI_FORMAT_R16G16B16A16_FLOAT);
        if (!s_col) { set_reason(reason_out, reason_cap, "XeSS colour intermediate failed"); return 0; }
    }
    if (!direct_dep && !s_dep) {
        s_dep = make_tex(s_in_w, s_in_h, DXGI_FORMAT_R32_FLOAT);
        if (!s_dep) { set_reason(reason_out, reason_cap, "XeSS depth intermediate failed"); return 0; }
    }
    if (!direct_out && !s_out) {
        s_out = make_tex(s_out_w, s_out_h, DXGI_FORMAT_R16G16B16A16_FLOAT);
        if (!s_out) { set_reason(reason_out, reason_cap, "XeSS output intermediate failed"); return 0; }
    }

    /* 1. Convert colour (only if UNORM16) and/or depth (only if typeless) to XeSS formats. */
    if (!direct_col && !direct_dep) {
        run_copy(cl, s_pso_in, write_set(in_col_res, in_dep_res, s_col, s_dep), rw, rh);
        barrier(cl, s_col, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, s_dep);
    } else if (!direct_col) {
        run_copy(cl, s_pso_out, write_set(in_col_res, nullptr, s_col, nullptr), rw, rh);
        barrier(cl, s_col, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    } else if (!direct_dep) {
        run_copy(cl, s_pso_in_dep, write_set(nullptr, in_dep_res, nullptr, s_dep), rw, rh);
        barrier(cl, s_dep, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    }

    ID3D12Resource* mask_res = nullptr;
    if (s_use_mask) {
        if (ev->struct_size >= sizeof(Pt5UpscaleEval) && ev->mask) {
            mask_res = (ID3D12Resource*)ev->mask;
        } else {
            if (!s_zero_cleared) {
                run_copy(cl, s_pso_zero, write_set(nullptr, nullptr, nullptr, s_zero_mask), s_in_w, s_in_h);
                barrier(cl, s_zero_mask, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                s_zero_cleared = true;
            }
            mask_res = s_zero_mask;
        }
    }

    if (s_xess.SetVelocityScale && (ev->mv_scale_x != s_mv_sx || ev->mv_scale_y != s_mv_sy)) {
        s_mv_sx = ev->mv_scale_x;
        s_mv_sy = ev->mv_scale_y;
        s_xess.SetVelocityScale(s_ctx, s_mv_sx, s_mv_sy);
    }

    auto clamp_jit = [](float v) -> float {
        return v < -0.5f ? -0.5f : (v > 0.5f ? 0.5f : v);
    };

    /* 2. Intel XeSS execute. */
    xess_d3d12_execute_params_t p = {};
    p.pColorTexture               = direct_col ? in_col_res : s_col;
    p.pVelocityTexture            = (ID3D12Resource*)ev->mv;
    p.pDepthTexture               = direct_dep ? in_dep_res : s_dep;
    p.pResponsivePixelMaskTexture = mask_res;
    p.pOutputTexture              = direct_out ? out_res : s_out;
    p.jitterOffsetX               = clamp_jit(s_jit_sign * ev->jitter_x);
    p.jitterOffsetY               = clamp_jit(s_jit_sign * ev->jitter_y);
    p.exposureScale               = 1.0f;
    p.resetHistory                = ev->reset ? 1u : 0u;
    p.inputWidth                  = rw;
    p.inputHeight                 = rh;

    xess_result_t rc = s_xess.D3D12Execute(s_ctx, cl, &p);

    if (!direct_col && !direct_dep) {
        barrier(cl, s_col, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, s_dep);
    } else if (!direct_col) {
        barrier(cl, s_col, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    } else if (!direct_dep) {
        barrier(cl, s_dep, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    }

    if (rc < XESS_RESULT_SUCCESS) {
        char buf[96];
        snprintf(buf, sizeof buf, "xessD3D12Execute failed: %s (%d)", xess_result_str(rc), (int)rc);
        set_reason(reason_out, reason_cap, buf);
        return 0;
    }

    /* 3. Copy XeSS output only if the renderer's output wasn't XeSS-native. */
    if (!direct_out) {
        barrier(cl, s_out, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        run_copy(cl, s_pso_out, write_set(s_out, nullptr, out_res, nullptr), s_out_w, s_out_h);
        barrier(cl, s_out, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    }

    if (!s_evals++)
        fprintf(stderr, "[xess] first eval: render %ux%u -> %ux%u, direct_col=%d direct_dep=%d direct_out=%d, jitter (%.3f, %.3f)\n",
                rw, rh, s_out_w, s_out_h, direct_col ? 1 : 0, direct_dep ? 1 : 0, direct_out ? 1 : 0,
                (double)p.jitterOffsetX, (double)p.jitterOffsetY);
    return 1;
}

PT5_EXPORT void pt5_upscale_shutdown(void* d3d12_device)
{
    (void)d3d12_device;
    pt5_upscale_destroy_feature();
    if (s_ctx && s_xess.DestroyContext) {
        s_xess.DestroyContext(s_ctx);
        s_ctx = nullptr;
    }
    release(s_pso_in);
    release(s_pso_in_dep);
    release(s_pso_out);
    release(s_pso_zero);
    release(s_rs);
    release(s_heap);
    if (s_mod) {
        FreeLibrary(s_mod);
        s_mod = nullptr;
    }
    memset(&s_xess, 0, sizeof s_xess);
    s_dev = nullptr;
    s_inited = false;
}
