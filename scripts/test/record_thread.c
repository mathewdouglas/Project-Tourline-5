/* RSX_RECORD_THREAD: the same calls, made directly and through the queue, must reach the list the same.
 * 1. A made-up list that writes down every call with all it points at: random calls of every kind, also methods the
 *    queue does not know (integers, floats and arguments on the stack), and calls made from inside a call.
 * 2. A real list on Windows' software renderer: the same scene drawn both ways, compared to the byte.
 * Built and run by record_thread.py. */
#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <d3d12.h>
#include <d3dcompiler.h>
#include <dxgi1_4.h>
#include <intrin.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
#define RSX_RECORD_TEST
#include "rsx_record_thread.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)

/* ---- 1. the list that writes everything down ---- */
static u8 *trace, *ta, *tb; static size_t tn, na, nb;
#define TCAP (512u << 20)
static void t_(const void* p, size_t n) { if (tn + n <= TCAP) memcpy(trace + tn, p, n); tn += n; }
static void t4(u32 v) { t_(&v, 4); }
static void t8(u64 v) { t_(&v, 8); }
#define F(name) static void STDMETHODCALLTYPE f_##name
#define L ID3D12GraphicsCommandList* cl
F(DrawInstanced)(L, UINT a, UINT b, UINT c, UINT d) { t4(1); t4(a); t4(b); t4(c); t4(d); }
F(DrawIndexedInstanced)(L, UINT a, UINT b, UINT c, INT d, UINT e) { t4(2); t4(a); t4(b); t4(c); t4((u32)d); t4(e); }
F(Dispatch)(L, UINT a, UINT b, UINT c) { t4(3); t4(a); t4(b); t4(c); }
F(CopyBufferRegion)(L, ID3D12Resource* a, UINT64 b, ID3D12Resource* c, UINT64 d, UINT64 e) { t4(4); t8((u64)a); t8(b); t8((u64)c); t8(d); t8(e); }
F(CopyTextureRegion)(L, const D3D12_TEXTURE_COPY_LOCATION* d, UINT x, UINT y, UINT z, const D3D12_TEXTURE_COPY_LOCATION* s, const D3D12_BOX* b)
{ t4(5); t_(d, sizeof *d); t_(s, sizeof *s); t4(x); t4(y); t4(z); t4(b != NULL); if (b) t_(b, sizeof *b); }
/* the driver's own code uses the list from inside a call */
F(CopyResource)(L, ID3D12Resource* a, ID3D12Resource* b) { t4(6); t8((u64)a); t8((u64)b); cl->lpVtbl->CopyBufferRegion(cl, a, 1, b, 2, 3); cl->lpVtbl->SetMarker(cl, 77, NULL, 5); t4(66); }
F(ResolveSubresource)(L, ID3D12Resource* a, UINT b, ID3D12Resource* c, UINT d, DXGI_FORMAT e) { t4(7); t8((u64)a); t4(b); t8((u64)c); t4(d); t4(e); }
F(IASetPrimitiveTopology)(L, D3D12_PRIMITIVE_TOPOLOGY t) { t4(8); t4(t); }
F(RSSetViewports)(L, UINT n, const D3D12_VIEWPORT* v) { t4(9); t4(n); t_(v, n * sizeof *v); }
F(RSSetScissorRects)(L, UINT n, const D3D12_RECT* v) { t4(10); t4(n); t_(v, n * sizeof *v); }
F(OMSetBlendFactor)(L, const FLOAT f[4]) { t4(11); t4(f != NULL); if (f) t_(f, 16); }
F(OMSetStencilRef)(L, UINT r) { t4(12); t4(r); }
F(SetPipelineState)(L, ID3D12PipelineState* p) { t4(13); t8((u64)p); }
F(ResourceBarrier)(L, UINT n, const D3D12_RESOURCE_BARRIER* b) { for (UINT i = 0; i < n; i++) { t4(14); t_(b + i, sizeof *b); } }
F(SetDescriptorHeaps)(L, UINT n, ID3D12DescriptorHeap* const* h) { t4(15); t4(n); t_(h, n * 8); }
F(SetComputeRootSignature)(L, ID3D12RootSignature* r) { t4(16); t8((u64)r); }
F(SetGraphicsRootSignature)(L, ID3D12RootSignature* r) { t4(17); t8((u64)r); }
F(SetComputeRootDescriptorTable)(L, UINT i, D3D12_GPU_DESCRIPTOR_HANDLE h) { t4(18); t4(i); t8(h.ptr); }
F(SetGraphicsRootDescriptorTable)(L, UINT i, D3D12_GPU_DESCRIPTOR_HANDLE h) { t4(19); t4(i); t8(h.ptr); }
static void n32(u32 k, UINT i, UINT n, const void* v, UINT o) { t4(k); t4(i); t4(n); t4(o); t_(v, n * 4); }   /* one value or many: the same call */
F(SetComputeRoot32BitConstant)(L, UINT i, UINT v, UINT o) { n32(20, i, 1, &v, o); }
F(SetGraphicsRoot32BitConstant)(L, UINT i, UINT v, UINT o) { n32(21, i, 1, &v, o); }
F(SetComputeRoot32BitConstants)(L, UINT i, UINT n, const void* v, UINT o) { n32(20, i, n, v, o); }
F(SetGraphicsRoot32BitConstants)(L, UINT i, UINT n, const void* v, UINT o) { n32(21, i, n, v, o); }
#define ADDR(name, k) F(name)(L, UINT i, D3D12_GPU_VIRTUAL_ADDRESS a) { t4(k); t4(i); t8(a); }
ADDR(SetComputeRootConstantBufferView, 24) ADDR(SetGraphicsRootConstantBufferView, 25) ADDR(SetComputeRootShaderResourceView, 26)
ADDR(SetGraphicsRootShaderResourceView, 27) ADDR(SetComputeRootUnorderedAccessView, 28) ADDR(SetGraphicsRootUnorderedAccessView, 29)
F(IASetIndexBuffer)(L, const D3D12_INDEX_BUFFER_VIEW* v) { t4(30); t4(v != NULL); if (v) t_(v, sizeof *v); }
F(IASetVertexBuffers)(L, UINT s, UINT n, const D3D12_VERTEX_BUFFER_VIEW* v) { t4(31); t4(s); t4(n); t4(v != NULL); if (v) t_(v, n * sizeof *v); }
F(OMSetRenderTargets)(L, UINT n, const D3D12_CPU_DESCRIPTOR_HANDLE* r, BOOL one, const D3D12_CPU_DESCRIPTOR_HANDLE* d)
{ t4(32); t4(n); t4(one != 0); t4(r != NULL); if (r) t_(r, (one ? (n ? 1 : 0) : n) * 8); t4(d != NULL); if (d) t_(d, 8); }
F(ClearDepthStencilView)(L, D3D12_CPU_DESCRIPTOR_HANDLE h, D3D12_CLEAR_FLAGS f, FLOAT d, UINT8 s, UINT n, const D3D12_RECT* r)
{ t4(33); t8(h.ptr); t4(f); t_(&d, 4); t4(s); t4(r ? n : 0); if (r) t_(r, n * sizeof *r); }
F(ClearRenderTargetView)(L, D3D12_CPU_DESCRIPTOR_HANDLE h, const FLOAT c[4], UINT n, const D3D12_RECT* r)
{ t4(34); t8(h.ptr); t_(c, 16); t4(r ? n : 0); if (r) t_(r, n * sizeof *r); }
F(BeginQuery)(L, ID3D12QueryHeap* h, D3D12_QUERY_TYPE t, UINT i) { t4(35); t8((u64)h); t4(t); t4(i); }
F(EndQuery)(L, ID3D12QueryHeap* h, D3D12_QUERY_TYPE t, UINT i) { t4(36); t8((u64)h); t4(t); t4(i); }
F(ResolveQueryData)(L, ID3D12QueryHeap* h, D3D12_QUERY_TYPE t, UINT i, UINT n, ID3D12Resource* d, UINT64 o) { t4(37); t8((u64)h); t4(t); t4(i); t4(n); t8((u64)d); t8(o); }
F(SetMarker)(L, UINT a, const void* p, UINT n) { t4(38); t4(a); t8((u64)p); t4(n); }
static HRESULT STDMETHODCALLTYPE f_Close(L) { t4(39); return 0x1234; }
/* later interfaces: floats, and more arguments than fit in registers */
typedef void (STDMETHODCALLTYPE *bounds_t)(L, FLOAT a, FLOAT b, FLOAT c);
typedef u64 (STDMETHODCALLTYPE *nine_t)(L, u64 a, FLOAT b, u64 c, u64 d, double e, u32 f, FLOAT g, u64 h);
static void STDMETHODCALLTYPE f_bounds(L, FLOAT a, FLOAT b, FLOAT c) { t4(40); t_(&a, 4); t_(&b, 4); t_(&c, 4); }
static u64 STDMETHODCALLTYPE f_nine(L, u64 a, FLOAT b, u64 c, u64 d, double e, u32 f, FLOAT g, u64 h) { t4(41); t8(a); t_(&b, 4); t8(c); t8(d); t_(&e, 8); t4(f); t_(&g, 4); t8(h); return a ^ h; }
static RecVtbl fv; static struct { ID3D12GraphicsCommandListVtbl* lpVtbl; } fake;

static u64 rs; static u32 rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return (u32)(rs >> 16); }
static u64 rnd8(void) { u64 a = rnd(); return a << 32 | rnd(); }
static void fill(void* p, size_t n) { u8* b = (u8*)p; for (size_t i = 0; i < n; i++) b[i] = (u8)rnd(); }
static void calls(ID3D12GraphicsCommandList* cl, u64 seed, u32 count, int queue)
{
    ID3D12GraphicsCommandListVtbl* m; u8 a[256 * 80], b[256]; rs = seed;
    for (u32 k = 0; k < count; k++) {
        if (queue && !s_rec.cl) rec_hook(cl);
        m = cl->lpVtbl;   /* as a caller does: the table of the moment */
        const u32 w = rnd() % 1000u; const u32 op = w < 3 ? 37 + w : w % 37u; const u32 n = 1 + rnd() % 8u;
        fill(a, 8 * 48); fill(b, 96);
        const u64 q0 = *(u64*)a, q1 = *(u64*)(a + 8), q2 = *(u64*)(a + 16);
        const u32 x = *(u32*)(a + 24), y = *(u32*)(a + 28), z = *(u32*)(a + 32), v = *(u32*)(a + 36);
        D3D12_CPU_DESCRIPTOR_HANDLE ch; ch.ptr = q0; D3D12_GPU_DESCRIPTOR_HANDLE gh; gh.ptr = q0;
        const FLOAT fl = (FLOAT)x / 3.0f; const D3D12_RECT* rc = v & 1 ? (const D3D12_RECT*)b : NULL;
        switch (op) {
        case 0: m->DrawInstanced(cl, x, y, z, v); break;
        case 1: m->DrawIndexedInstanced(cl, x, y, z, (INT)v, x ^ y); break;
        case 2: m->Dispatch(cl, x, y, z); break;
        case 3: m->CopyBufferRegion(cl, (void*)q0, q1, (void*)q2, x, y); break;
        case 4: m->CopyTextureRegion(cl, (void*)a, x, y, z, (void*)(a + 64), v & 1 ? (void*)b : NULL); break;
        case 5: m->CopyResource(cl, (void*)q0, (void*)q1); break;
        case 6: m->ResolveSubresource(cl, (void*)q0, x, (void*)q1, y, (DXGI_FORMAT)z); break;
        case 7: m->IASetPrimitiveTopology(cl, (D3D12_PRIMITIVE_TOPOLOGY)x); break;
        case 8: m->RSSetViewports(cl, n, (void*)a); break;
        case 9: m->RSSetScissorRects(cl, n, (void*)a); break;
        case 10: m->OMSetBlendFactor(cl, v & 1 ? (void*)a : NULL); break;
        case 11: m->OMSetStencilRef(cl, x); break;
        case 12: m->SetPipelineState(cl, (void*)q0); break;
        case 13: { const u32 nb_ = v % 50 ? n : 1 + v % 600; D3D12_RESOURCE_BARRIER* bb = malloc(nb_ * sizeof *bb); fill(bb, nb_ * sizeof *bb); m->ResourceBarrier(cl, nb_, bb); fill(bb, 32); free(bb); break; }
        case 14: m->SetDescriptorHeaps(cl, 1 + (v & 1), (void*)a); break;
        case 15: m->SetComputeRootSignature(cl, (void*)q0); break;
        case 16: m->SetGraphicsRootSignature(cl, (void*)q0); break;
        case 17: m->SetComputeRootDescriptorTable(cl, x, gh); break;
        case 18: m->SetGraphicsRootDescriptorTable(cl, x, gh); break;
        case 19: m->SetComputeRoot32BitConstant(cl, x, y, z); break;
        case 20: m->SetGraphicsRoot32BitConstant(cl, x, y, z); break;
        case 21: m->SetComputeRoot32BitConstants(cl, x, 1 + v % 64, a, z); break;
        case 22: m->SetGraphicsRoot32BitConstants(cl, x, 1 + v % 64, a, z); break;
        case 23: m->SetComputeRootConstantBufferView(cl, x, q0); break;
        case 24: m->SetGraphicsRootConstantBufferView(cl, x, q0); break;
        case 25: m->SetComputeRootShaderResourceView(cl, x, q0); break;
        case 26: m->SetGraphicsRootShaderResourceView(cl, x, q0); break;
        case 27: m->SetComputeRootUnorderedAccessView(cl, x, q0); break;
        case 28: m->SetGraphicsRootUnorderedAccessView(cl, x, q0); break;
        case 29: m->IASetIndexBuffer(cl, v & 1 ? (void*)a : NULL); break;
        case 30: m->IASetVertexBuffers(cl, x, n, v & 1 ? (void*)a : NULL); break;
        case 31: m->OMSetRenderTargets(cl, v & 2 ? n : 0, v & 2 ? (void*)a : NULL, v & 4, v & 1 ? (void*)b : NULL); break;
        case 32: m->ClearDepthStencilView(cl, ch, (D3D12_CLEAR_FLAGS)(1 + (v >> 4) % 3), fl, (UINT8)y, n % 6, rc); break;
        case 33: m->ClearRenderTargetView(cl, ch, (void*)(a + 40), n % 6, rc); break;
        case 34: m->BeginQuery(cl, (void*)q0, (D3D12_QUERY_TYPE)x, y); break;
        case 35: m->EndQuery(cl, (void*)q0, (D3D12_QUERY_TYPE)x, y); break;
        case 36: m->ResolveQueryData(cl, (void*)q0, (D3D12_QUERY_TYPE)(v & 7), x, y, (void*)q1, q2); break;
        case 37: m->SetMarker(cl, x, (void*)q0, y); break;
        case 38: ((bounds_t)((RecVtbl*)m)->p[62])(cl, fl, fl * 2, fl * 3); break;
        default: { const u64 g = ((nine_t)((RecVtbl*)m)->p[85])(cl, q0, fl, q1, q2, fl * 5.0, z, fl * 7, q2 ^ q1); if (g != (q0 ^ q2 ^ q1)) fails++; }
        }
        fill(a, 64); fill(b, 32);   /* the caller's memory is its own again */
        if (queue && !(rnd() % 300u)) rec_fence(); else if (!queue) rnd();
        if (queue && !(rnd() % 5000u)) { rec_direct(); CHECK(cl->lpVtbl == &fv.v, "own table not back"); } else if (!queue) rnd();
    }
    CHECK(cl->lpVtbl->Close(cl) == 0x1234, "Close result");
    CHECK(cl->lpVtbl == &fv.v, "own table not back after Close");
}
static void part1(void)
{
    ta = VirtualAlloc(NULL, TCAP, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE); tb = VirtualAlloc(NULL, TCAP, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
#define M(name) fv.v.name = f_##name;
    M(DrawInstanced) M(DrawIndexedInstanced) M(Dispatch) M(CopyBufferRegion) M(CopyTextureRegion) M(CopyResource) M(ResolveSubresource)
    M(IASetPrimitiveTopology) M(RSSetViewports) M(RSSetScissorRects) M(OMSetBlendFactor) M(OMSetStencilRef) M(SetPipelineState) M(ResourceBarrier)
    M(SetDescriptorHeaps) M(SetComputeRootSignature) M(SetGraphicsRootSignature) M(SetComputeRootDescriptorTable) M(SetGraphicsRootDescriptorTable)
    M(SetComputeRoot32BitConstant) M(SetGraphicsRoot32BitConstant) M(SetComputeRoot32BitConstants) M(SetGraphicsRoot32BitConstants)
    M(SetComputeRootConstantBufferView) M(SetGraphicsRootConstantBufferView) M(SetComputeRootShaderResourceView) M(SetGraphicsRootShaderResourceView)
    M(SetComputeRootUnorderedAccessView) M(SetGraphicsRootUnorderedAccessView) M(IASetIndexBuffer) M(IASetVertexBuffers) M(OMSetRenderTargets)
    M(ClearDepthStencilView) M(ClearRenderTargetView) M(BeginQuery) M(EndQuery) M(ResolveQueryData) M(SetMarker) M(Close)
    fv.p[62] = (void*)f_bounds; fv.p[85] = (void*)f_nine;
    fake.lpVtbl = &fv.v;
    u64 total = 0;
    for (u64 s = 1; s <= 12; s++) {
        const u32 count = s < 10 ? 20000u : 400000u;
        trace = ta; tn = 0; calls((void*)&fake, s * 0x9E3779B97F4A7C15ull, count, 0); na = tn;
        trace = tb; tn = 0; calls((void*)&fake, s * 0x9E3779B97F4A7C15ull, count, 1); nb = tn;
        CHECK(na <= TCAP, "trace too long");
        CHECK(na == nb && !memcmp(ta, tb, na), "round %llu: %zu and %zu bytes, or different ones", (unsigned long long)s, na, nb);
        total += na;
    }
    printf("made-up list: %.0f MB of calls the same both ways; %u waits, queue full %u times\n", total / 1048576.0, s_rec.fences, s_rec.full);
}

/* ---- 2. a real list ---- */
#define HR(x) do { HRESULT h_ = (x); if (FAILED(h_)) { printf("FAIL: %s: 0x%08lX (line %d)\n", #x, (unsigned long)h_, __LINE__); exit(1); } } while (0)
#define W 256
#define H 256
#define DRAWS 6000
static const char hlsl[] =
    "cbuffer C : register(b0) { float4 r; float4 c; uint k; };\n"
    "Texture2D<float4> t : register(t0);\n"
    "float4 vs(uint i : SV_VertexID) : SV_Position { float2 p = float2(i & 1, i >> 1); return float4(lerp(r.xy, r.zw, p), c.w, 1); }\n"
    "float4 ps0(float4 p : SV_Position) : SV_Target { return float4(c.rgb, 1); }\n"
    "float4 ps1(float4 p : SV_Position) : SV_Target { return float4(c.bgr * 0.5 + t.Load(int3(p.xy, 0)).rgb * 0.5, 0.5); }\n";
static ID3D12Device* dev; static ID3D12CommandQueue* cq; static ID3D12RootSignature* rsig; static ID3D12PipelineState* pso[2];
static ID3D12Resource *col[2], *dep, *rb, *qb; static ID3D12DescriptorHeap *rtvh, *dsvh, *srvh; static ID3D12QueryHeap* qh; static UINT pitch = (W * 4 + 255) & ~255u;
static ID3D12Resource* tex(DXGI_FORMAT f, D3D12_RESOURCE_FLAGS fl, D3D12_RESOURCE_STATES st)
{
    D3D12_HEAP_PROPERTIES hp = {D3D12_HEAP_TYPE_DEFAULT}; D3D12_RESOURCE_DESC d = {0}; ID3D12Resource* r;
    d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D; d.Width = W; d.Height = H; d.DepthOrArraySize = 1; d.MipLevels = 1; d.Format = f; d.SampleDesc.Count = 1; d.Flags = fl;
    HR(ID3D12Device_CreateCommittedResource(dev, &hp, D3D12_HEAP_FLAG_NONE, &d, st, NULL, &IID_ID3D12Resource, (void**)&r)); return r;
}
static ID3D12Resource* readback(UINT64 n)
{
    D3D12_HEAP_PROPERTIES hp = {D3D12_HEAP_TYPE_READBACK}; D3D12_RESOURCE_DESC d = {0}; ID3D12Resource* r;
    d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; d.Width = n; d.Height = 1; d.DepthOrArraySize = 1; d.MipLevels = 1; d.SampleDesc.Count = 1; d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    HR(ID3D12Device_CreateCommittedResource(dev, &hp, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_COPY_DEST, NULL, &IID_ID3D12Resource, (void**)&r)); return r;
}
static ID3D12DescriptorHeap* heap(D3D12_DESCRIPTOR_HEAP_TYPE t, UINT n, int vis)
{
    D3D12_DESCRIPTOR_HEAP_DESC d = {t, n, vis ? D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE : D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0}; ID3D12DescriptorHeap* h;
    HR(ID3D12Device_CreateDescriptorHeap(dev, &d, &IID_ID3D12DescriptorHeap, (void**)&h)); return h;
}
static ID3DBlob* cc(const char* e, const char* p) { ID3DBlob *b = NULL, *x = NULL; HRESULT h = D3DCompile(hlsl, sizeof hlsl - 1, NULL, NULL, NULL, e, p, 0, 0, &b, &x); if (FAILED(h)) { printf("FAIL: %s\n", x ? (char*)ID3D10Blob_GetBufferPointer(x) : "?"); exit(1); } return b; }
static D3D12_CPU_DESCRIPTOR_HANDLE cpu(ID3D12DescriptorHeap* h) { D3D12_CPU_DESCRIPTOR_HANDLE c; h->lpVtbl->GetCPUDescriptorHandleForHeapStart(h, &c); return c; }
static void trans(ID3D12GraphicsCommandList* cl, ID3D12Resource* r, D3D12_RESOURCE_STATES a, D3D12_RESOURCE_STATES b)
{ D3D12_RESOURCE_BARRIER x = {0}; x.Transition.pResource = r; x.Transition.StateBefore = a; x.Transition.StateAfter = b; x.Transition.Subresource = 0xFFFFFFFFu; cl->lpVtbl->ResourceBarrier(cl, 1, &x); }

static double record(ID3D12GraphicsCommandList* cl, int queue)
{
    /* view 0 is written anew for the other target again and again: the calls before must still have the old one */
    D3D12_CPU_DESCRIPTOR_HANDLE rt = cpu(rtvh), ds = cpu(dsvh); D3D12_GPU_DESCRIPTOR_HANDLE sv; srvh->lpVtbl->GetGPUDescriptorHandleForHeapStart(srvh, &sv);
    LARGE_INTEGER f, a, b; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&a);
    rs = 0x1234567u; int on = 0;
    if (queue) rec_hook(cl);
    const FLOAT z[4] = {0, 0, 0, 1};
    /* both targets start empty: the second is read before it is drawn to, and held the picture before */
    ID3D12Device_CreateRenderTargetView(dev, col[1], NULL, rt);
    trans(cl, col[1], D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
    cl->lpVtbl->ClearRenderTargetView(cl, rt, z, 0, NULL);
    rec_fence(); ID3D12Device_CreateRenderTargetView(dev, col[0], NULL, rt);
    trans(cl, col[0], D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
    cl->lpVtbl->ClearRenderTargetView(cl, rt, z, 0, NULL); cl->lpVtbl->ClearDepthStencilView(cl, ds, D3D12_CLEAR_FLAG_DEPTH, 1, 0, 0, NULL);
    for (int d = 0; d < DRAWS; d++) {
        if (queue && !s_rec.cl) rec_hook(cl);
        if (d % 500 == 0) {
            if (d) {
                trans(cl, col[on], D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE); on ^= 1;
                trans(cl, col[on], D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
                rec_fence(); ID3D12Device_CreateRenderTargetView(dev, col[on], NULL, rt);
            } else trans(cl, col[1], D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            cl->lpVtbl->SetGraphicsRootSignature(cl, rsig); cl->lpVtbl->SetDescriptorHeaps(cl, 1, &srvh);
            cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
            cl->lpVtbl->OMSetRenderTargets(cl, 1, &rt, FALSE, &ds);
            D3D12_GPU_DESCRIPTOR_HANDLE h = sv; h.ptr += (UINT64)(on ^ 1) * dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
            cl->lpVtbl->SetGraphicsRootDescriptorTable(cl, 1, h);
            const D3D12_RECT r = {rnd() % 128, rnd() % 128, 128 + rnd() % 128, 128 + rnd() % 128}; const FLOAT c[4] = {rnd() % 256 / 255.f, 0.5f, 0.25f, 1};
            cl->lpVtbl->ClearRenderTargetView(cl, rt, c, 1, &r);
            cl->lpVtbl->BeginQuery(cl, qh, D3D12_QUERY_TYPE_OCCLUSION, (UINT)d / 500);
        }
        if (d % 1700 == 1699) {   /* a richer interface, as an upscaler asks for it */
            ID3D12GraphicsCommandList1* c1 = NULL;
            HR(cl->lpVtbl->QueryInterface(cl, &IID_ID3D12GraphicsCommandList1, (void**)&c1));
            if (queue) CHECK(!s_rec.cl, "QueryInterface did not end the queue");
            c1->lpVtbl->OMSetStencilRef(c1, 3); c1->lpVtbl->Release(c1);
        }
        D3D12_VIEWPORT vp = {0, 0, W, H, 0, 1}; D3D12_RECT sc = {rnd() % 100, rnd() % 100, 100 + rnd() % 156, 100 + rnd() % 156};
        FLOAT k[9]; for (int i = 0; i < 4; i++) k[i] = rnd() % 2000 / 1000.f - 1.f;
        for (int i = 4; i < 8; i++) k[i] = rnd() % 1000 / 1000.f; k[8] = 0;
        cl->lpVtbl->RSSetViewports(cl, 1, &vp); cl->lpVtbl->RSSetScissorRects(cl, 1, &sc);
        cl->lpVtbl->SetPipelineState(cl, pso[rnd() & 1]); cl->lpVtbl->SetGraphicsRoot32BitConstants(cl, 0, 9, k, 0);
        cl->lpVtbl->DrawInstanced(cl, 4, 1, 0, 0);
        if (d % 500 == 499) cl->lpVtbl->EndQuery(cl, qh, D3D12_QUERY_TYPE_OCCLUSION, (UINT)d / 500);
    }
    trans(cl, col[on], D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
    trans(cl, col[on ^ 1], D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_SOURCE);
    for (int i = 0; i < 2; i++) {
        D3D12_TEXTURE_COPY_LOCATION s = {0}, t = {0}; s.pResource = col[i]; t.pResource = rb; t.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        t.PlacedFootprint.Offset = (UINT64)i * pitch * H; t.PlacedFootprint.Footprint.Format = DXGI_FORMAT_R8G8B8A8_UNORM; t.PlacedFootprint.Footprint.Width = W;
        t.PlacedFootprint.Footprint.Height = H; t.PlacedFootprint.Footprint.Depth = 1; t.PlacedFootprint.Footprint.RowPitch = pitch;
        cl->lpVtbl->CopyTextureRegion(cl, &t, 0, 0, 0, &s, NULL);
    }
    cl->lpVtbl->ResolveQueryData(cl, qh, D3D12_QUERY_TYPE_OCCLUSION, 0, DRAWS / 500, qb, 0);
    QueryPerformanceCounter(&b);
    HR(cl->lpVtbl->Close(cl));
    return (double)(b.QuadPart - a.QuadPart) * 1000 / (double)f.QuadPart;
}
static void part2(int hw)
{
    IDXGIFactory4* fac; IDXGIAdapter* ad = NULL; HR(CreateDXGIFactory1(&IID_IDXGIFactory4, (void**)&fac));
    if (!hw) HR(fac->lpVtbl->EnumWarpAdapter(fac, &IID_IDXGIAdapter, (void**)&ad));
    HR(D3D12CreateDevice((IUnknown*)ad, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device, (void**)&dev));
    D3D12_COMMAND_QUEUE_DESC qd = {0}; HR(ID3D12Device_CreateCommandQueue(dev, &qd, &IID_ID3D12CommandQueue, (void**)&cq));
    D3D12_DESCRIPTOR_RANGE rg = {D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0, 0}; D3D12_ROOT_PARAMETER rp[2] = {0};
    rp[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; rp[0].Constants.Num32BitValues = 9; rp[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    rp[1].DescriptorTable.NumDescriptorRanges = 1; rp[1].DescriptorTable.pDescriptorRanges = &rg;
    D3D12_ROOT_SIGNATURE_DESC sd = {2, rp, 0, NULL, 0}; ID3DBlob* sb; HR(D3D12SerializeRootSignature(&sd, D3D_ROOT_SIGNATURE_VERSION_1, &sb, NULL));
    HR(ID3D12Device_CreateRootSignature(dev, 0, ID3D10Blob_GetBufferPointer(sb), ID3D10Blob_GetBufferSize(sb), &IID_ID3D12RootSignature, (void**)&rsig));
    ID3DBlob* vs = cc("vs", "vs_5_0");
    for (int i = 0; i < 2; i++) {
        ID3DBlob* ps = cc(i ? "ps1" : "ps0", "ps_5_0"); D3D12_GRAPHICS_PIPELINE_STATE_DESC p = {0}; p.pRootSignature = rsig;
        p.VS.pShaderBytecode = ID3D10Blob_GetBufferPointer(vs); p.VS.BytecodeLength = ID3D10Blob_GetBufferSize(vs); p.PS.pShaderBytecode = ID3D10Blob_GetBufferPointer(ps); p.PS.BytecodeLength = ID3D10Blob_GetBufferSize(ps);
        p.BlendState.RenderTarget[0].RenderTargetWriteMask = 15; p.SampleMask = ~0u; p.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID; p.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        p.DepthStencilState.DepthEnable = TRUE; p.DepthStencilState.DepthWriteMask = i ? D3D12_DEPTH_WRITE_MASK_ZERO : D3D12_DEPTH_WRITE_MASK_ALL; p.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
        p.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE; p.NumRenderTargets = 1; p.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM; p.DSVFormat = DXGI_FORMAT_D32_FLOAT; p.SampleDesc.Count = 1;
        HR(ID3D12Device_CreateGraphicsPipelineState(dev, &p, &IID_ID3D12PipelineState, (void**)&pso[i]));
    }
    for (int i = 0; i < 2; i++) col[i] = tex(DXGI_FORMAT_R8G8B8A8_UNORM, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
    dep = tex(DXGI_FORMAT_D32_FLOAT, D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL, D3D12_RESOURCE_STATE_DEPTH_WRITE);
    rtvh = heap(D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1, 0); dsvh = heap(D3D12_DESCRIPTOR_HEAP_TYPE_DSV, 1, 0); srvh = heap(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 2, 1);
    ID3D12Device_CreateDepthStencilView(dev, dep, NULL, cpu(dsvh));
    for (int i = 0; i < 2; i++) { D3D12_CPU_DESCRIPTOR_HANDLE h = cpu(srvh); h.ptr += (SIZE_T)i * dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV); ID3D12Device_CreateShaderResourceView(dev, col[i], NULL, h); }
    D3D12_QUERY_HEAP_DESC hd = {D3D12_QUERY_HEAP_TYPE_OCCLUSION, DRAWS / 500, 0}; HR(ID3D12Device_CreateQueryHeap(dev, &hd, &IID_ID3D12QueryHeap, (void**)&qh));
    rb = readback((UINT64)pitch * H * 2); qb = readback(4096);
    ID3D12CommandAllocator* al; ID3D12GraphicsCommandList* cl; ID3D12Fence* fe; HANDLE ev = CreateEventA(NULL, 0, 0, NULL); UINT64 fv_ = 0;
    HR(ID3D12Device_CreateCommandAllocator(dev, D3D12_COMMAND_LIST_TYPE_DIRECT, &IID_ID3D12CommandAllocator, (void**)&al));
    HR(ID3D12Device_CreateCommandList(dev, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, al, NULL, &IID_ID3D12GraphicsCommandList, (void**)&cl)); HR(cl->lpVtbl->Close(cl));
    HR(ID3D12Device_CreateFence(dev, 0, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void**)&fe));
    const size_t n = (size_t)pitch * H * 2, m = DRAWS / 500 * 8; u8* ref = malloc(n + m); double ms[2] = {0, 0};
    for (int k = 0; k < 9; k++) {
        const int queue = k & 1;
        HR(al->lpVtbl->Reset(al)); HR(cl->lpVtbl->Reset(cl, al, NULL));
        s_rec.busy_tsc = 0;
        const double t = record(cl, queue); if (k > 2) ms[queue] += t / 3;
        ID3D12CommandList* e[] = {(ID3D12CommandList*)cl}; cq->lpVtbl->ExecuteCommandLists(cq, 1, e); HR(cq->lpVtbl->Signal(cq, fe, ++fv_)); HR(fe->lpVtbl->SetEventOnCompletion(fe, fv_, ev)); WaitForSingleObject(ev, INFINITE);
        HR(ID3D12Device_GetDeviceRemovedReason(dev));
        u8 *p, *q; HR(rb->lpVtbl->Map(rb, 0, NULL, (void**)&p)); HR(qb->lpVtbl->Map(qb, 0, NULL, (void**)&q));
        if (!k) {
            memcpy(ref, p, n); memcpy(ref + n, q, m); u32 colours = 0, last = 0;
            for (u32 i = 0; i < n / 4; i++) if (((u32*)ref)[i] != last) { last = ((u32*)ref)[i]; colours++; }
            CHECK(colours > 5000, "the scene is empty (%u changes of colour)", colours);
        }
        else { CHECK(!memcmp(ref, p, n), "picture %d (%s) differs", k, queue ? "queue" : "direct"); CHECK(!memcmp(ref + n, q, m), "counted pixels differ in %d", k); }
        rb->lpVtbl->Unmap(rb, 0, NULL); qb->lpVtbl->Unmap(qb, 0, NULL);
    }
    printf("%s: 8 pictures of %d draws the same; the calling thread needs %.2f ms directly, %.2f ms with the queue (its last wait included)\n", hw ? "graphics card" : "software renderer", DRAWS, ms[0], ms[1]);
}
int main(int argc, char** argv)
{
    if (!rec_make()) { printf("FAIL: no thread\n"); return 1; }
    part1();
    part2(argc > 1 && argv[1][0] == 'h');
    printf(fails ? "FAILED: %d\n" : "PASS\n", fails);
    return fails != 0;
}
