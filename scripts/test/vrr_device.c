/* rsx_vrr.h on a real window, D3D12 queue and cleared backbuffers (vrr_policy.py --device). A few seconds; a watchdog
 * ends it at 25 s. Never goes exclusive fullscreen and changes no display, driver or Windows setting. S_OK means the
 * API accepted the call, not that the monitor runs variable refresh. */
#define COBJMACROS
#define CINTERFACE
#define INITGUID
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <stdio.h>
#include "rsx_vrr.h"
#pragma comment(lib, "d3d12.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "dxguid.lib")

#define N 3
static int g_fail;
#define CHECK(c, ...) do { if (!(c)) { g_fail++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
static ID3D12Device* dev; static ID3D12CommandQueue* q; static IDXGIFactory4* fac; static ID3D12InfoQueue* iq;
static HWND wnd; static IDXGISwapChain3* sc; static ID3D12Resource* bb[N]; static ID3D12DescriptorHeap* heap;
static ID3D12CommandAllocator* al[N]; static ID3D12GraphicsCommandList* cl; static ID3D12Fence* fence; static HANDLE ev;
static UINT64 fv, fval[N]; static UINT inc; static int frameno;

static DWORD WINAPI watchdog(LPVOID p) { (void)p; Sleep(25000); printf("FAIL watchdog\n"); fflush(stdout); TerminateProcess(GetCurrentProcess(), 3); return 0; }
static void pump(void) { MSG m; while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageA(&m); } }
static void wait_all(void)
{
    q->lpVtbl->Signal(q, fence, ++fv);
    if (fence->lpVtbl->GetCompletedValue(fence) < fv) { fence->lpVtbl->SetEventOnCompletion(fence, fv, ev); WaitForSingleObject(ev, 5000); }
}
/* Clear the current backbuffer (PRESENT -> RT -> PRESENT) and submit; returns its index. */
static UINT render(void)
{
    const UINT i = sc->lpVtbl->GetCurrentBackBufferIndex(sc);
    D3D12_RESOURCE_BARRIER b = {0}; D3D12_CPU_DESCRIPTOR_HANDLE h; float c[4] = { 0, 0, 0, 1 }; ID3D12CommandList* l;
    pump();
    if (fence->lpVtbl->GetCompletedValue(fence) < fval[i]) { fence->lpVtbl->SetEventOnCompletion(fence, fval[i], ev); WaitForSingleObject(ev, 5000); }
    al[i]->lpVtbl->Reset(al[i]); cl->lpVtbl->Reset(cl, al[i], NULL);
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION; b.Transition.pResource = bb[i];
    b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    b.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT; b.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
    cl->lpVtbl->ResourceBarrier(cl, 1, &b);
    heap->lpVtbl->GetCPUDescriptorHandleForHeapStart(heap, &h); h.ptr += (SIZE_T)i * inc;
    c[2] = 0.2f + 0.02f * (frameno++ % 20);
    cl->lpVtbl->ClearRenderTargetView(cl, h, c, 0, NULL);
    b.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET; b.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
    cl->lpVtbl->ResourceBarrier(cl, 1, &b);
    CHECK(SUCCEEDED(cl->lpVtbl->Close(cl)), "Close");
    l = (ID3D12CommandList*)cl; q->lpVtbl->ExecuteCommandLists(q, 1, &l);
    return i;
}
static void done(UINT i) { q->lpVtbl->Signal(q, fence, ++fv); fval[i] = fv; }

static HRESULT open_chain(RsxVrr* v, int borderless)
{
    DXGI_SWAP_CHAIN_DESC1 d = {0}; IDXGISwapChain1* s1 = NULL; HRESULT hr; RECT r = { 100, 100, 420, 280 };
    if (borderless) { r.left = r.top = 0; r.right = GetSystemMetrics(SM_CXSCREEN); r.bottom = GetSystemMetrics(SM_CYSCREEN); }
    wnd = CreateWindowExA(borderless ? WS_EX_NOACTIVATE : 0, "vrrtest", "vrr test", borderless ? WS_POPUP : WS_OVERLAPPEDWINDOW, r.left, r.top, r.right - r.left, r.bottom - r.top, NULL, NULL, GetModuleHandle(NULL), NULL);
    ShowWindow(wnd, SW_SHOWNOACTIVATE); pump();
    GetClientRect(wnd, &r);
    d.Width = r.right; d.Height = r.bottom; d.Format = DXGI_FORMAT_R8G8B8A8_UNORM; d.SampleDesc.Count = 1;
    d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; d.BufferCount = N; d.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    hr = rsx_vrr_create_chain(v, fac, (IUnknown*)q, wnd, &d, &s1);
    CHECK(SUCCEEDED(hr), "create chain 0x%08lX", hr);
    fac->lpVtbl->MakeWindowAssociation(fac, wnd, DXGI_MWA_NO_ALT_ENTER);
    s1->lpVtbl->QueryInterface(s1, &IID_IDXGISwapChain3, (void**)&sc); s1->lpVtbl->Release(s1);
    for (UINT i = 0; i < N; i++) {
        D3D12_CPU_DESCRIPTOR_HANDLE h; heap->lpVtbl->GetCPUDescriptorHandleForHeapStart(heap, &h); h.ptr += (SIZE_T)i * inc;
        sc->lpVtbl->GetBuffer(sc, i, &IID_ID3D12Resource, (void**)&bb[i]); dev->lpVtbl->CreateRenderTargetView(dev, bb[i], NULL, h); fval[i] = 0;
    }
    return hr;
}
static void close_chain(void)
{
    wait_all();
    for (int i = 0; i < N; i++) { bb[i]->lpVtbl->Release(bb[i]); bb[i] = NULL; }
    sc->lpVtbl->Release(sc); sc = NULL; DestroyWindow(wnd); pump(); wait_all();
}
static UINT chain_flags(void) { DXGI_SWAP_CHAIN_DESC1 d = {0}; sc->lpVtbl->GetDesc1(sc, &d); return d.Flags; }

static void mode(int borderless)
{
    const char* name = borderless ? "borderless" : "windowed"; RsxVrr v, off; RsxVrrPresent i; HRESULT hr; UINT k; BOOL full = TRUE;
    /* 1. Off: plain chain, today's arguments. */
    _putenv("RSX_VRR="); rsx_vrr_init(&off, fac); open_chain(&off, borderless);
    CHECK(chain_flags() == 0 && !off.flagged, "%s off chain flags 0x%X", name, chain_flags());
    for (int n = 0; n < 10; n++) { k = render(); hr = rsx_vrr_present(&off, sc, 1, 0, &i); done(k); CHECK(SUCCEEDED(hr) && i.sync == 1 && i.flags == 0, "off present 0x%08lX", hr); }
    printf("%s: off (1,0) last 0x%08lX, chain flags 0x%X\n", name, hr, chain_flags());
    /* 2. A real refusal: the plain chain, with the helper told it is flagged. DXGI refuses, the retry presents once. */
    { RsxVrr lie = off; lie.requested = lie.supported = lie.flagged = 1;
      UINT before = render(), after; hr = rsx_vrr_present(&lie, sc, 1, 0, &i); after = sc->lpVtbl->GetCurrentBackBufferIndex(sc); done(before);
      printf("%s: unflagged chain, tearing 0x%08lX -> retry (1,0) 0x%08lX, index %u -> %u, latched %d\n", name, i.first_hr, hr, before, after, lie.latched_off);
      CHECK(i.first_hr == DXGI_ERROR_INVALID_CALL && SUCCEEDED(hr) && i.retried && lie.latched_off && after == (before + 1) % N, "real fallback");
      for (int n = 0; n < 5; n++) { k = render(); hr = rsx_vrr_present(&lie, sc, 1, 0, &i); done(k); CHECK(SUCCEEDED(hr) && !i.flags && !i.retried, "after fallback 0x%08lX", hr); } }
    close_chain();
    /* 3. On. */
    _putenv("RSX_VRR=1"); rsx_vrr_init(&v, fac);
    printf("%s: feature query 0x%08lX supported %d\n", name, v.query_hr, v.supported);
    open_chain(&v, borderless);
    CHECK(v.flagged == v.supported && !!(chain_flags() & DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING) == v.flagged, "flag 0x%X", chain_flags());
    sc->lpVtbl->GetFullscreenState(sc, &full, NULL); CHECK(!full, "exclusive");
    if (v.flagged) {
        UINT a, b2; int tear = 0, occl = 0;
        for (int n = 0; n < 60; n++) { k = render(); hr = rsx_vrr_present(&v, sc, 1, 0, &i); done(k);
            CHECK(SUCCEEDED(hr) && i.sync == 0 && i.flags == DXGI_PRESENT_ALLOW_TEARING && !i.retried, "legal 0x%08lX", hr); tear += hr == S_OK; occl += hr == DXGI_STATUS_OCCLUDED; Sleep(4); }
        printf("%s: legal (0,ALLOW_TEARING): %d S_OK, %d occluded of 60, chain flags 0x%X\n", name, tear, occl, chain_flags());
        CHECK(tear > 0, "no displayed tearing present");
        /* Illegal control: interval 1 with the flag; then the same rendered buffer presented plain. */
        a = render(); hr = sc->lpVtbl->Present(sc, 1, DXGI_PRESENT_ALLOW_TEARING); b2 = sc->lpVtbl->GetCurrentBackBufferIndex(sc);
        printf("%s: illegal (1,ALLOW_TEARING) 0x%08lX, index %u -> %u\n", name, hr, a, b2);
        CHECK(hr == DXGI_ERROR_INVALID_CALL && a == b2, "illegal");
        hr = sc->lpVtbl->Present(sc, 1, 0); done(a); CHECK(SUCCEEDED(hr) && sc->lpVtbl->GetCurrentBackBufferIndex(sc) == (a + 1) % N, "plain after refusal 0x%08lX", hr);
        printf("%s: plain (1,0) on the same buffer 0x%08lX\n", name, hr);
        /* Non-tearing on the flagged chain, as generated frames use it. */
        for (int n = 0; n < 10; n++) { k = render(); hr = rsx_vrr_present(&v, sc, (UINT)(n & 1), 1, &i); done(k); CHECK(SUCCEEDED(hr) && i.sync == (UINT)(n & 1) && !i.flags, "generated 0x%08lX", hr); }
        printf("%s: plain (0|1,0) on the flagged chain, last 0x%08lX\n", name, hr);
        k = render(); hr = rsx_vrr_present(&v, sc, 1, 0, &i); done(k); CHECK(SUCCEEDED(hr) && i.flags, "tearing again 0x%08lX", hr);
    }
    close_chain();
}

int main(void)
{
    WNDCLASSA wc = {0}; D3D12_COMMAND_QUEUE_DESC qd = {0}; D3D12_DESCRIPTOR_HEAP_DESC hd = {0}; IDXGIFactory6* f6 = NULL; IDXGIAdapter1* ad = NULL; ID3D12Debug* dbg = NULL;
    setvbuf(stdout, NULL, _IONBF, 0); CloseHandle(CreateThread(NULL, 0, watchdog, NULL, 0, NULL));
    wc.lpfnWndProc = DefWindowProcA; wc.hInstance = GetModuleHandle(NULL); wc.lpszClassName = "vrrtest"; RegisterClassA(&wc);
    if (SUCCEEDED(D3D12GetDebugInterface(&IID_ID3D12Debug, (void**)&dbg)) && dbg) dbg->lpVtbl->EnableDebugLayer(dbg);
    printf("D3D12 debug layer: %s\n", dbg ? "on" : "not installed");
    if (FAILED(CreateDXGIFactory1(&IID_IDXGIFactory4, (void**)&fac))) return 2;
    if (SUCCEEDED(fac->lpVtbl->QueryInterface(fac, &IID_IDXGIFactory6, (void**)&f6))) f6->lpVtbl->EnumAdapterByGpuPreference(f6, 0, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, &IID_IDXGIAdapter1, (void**)&ad);
    if (ad) { DXGI_ADAPTER_DESC1 d; ad->lpVtbl->GetDesc1(ad, &d); printf("adapter: %ls\n", d.Description); }
    if (FAILED(D3D12CreateDevice((IUnknown*)ad, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device, (void**)&dev))) return 2;
    dev->lpVtbl->QueryInterface(dev, &IID_ID3D12InfoQueue, (void**)&iq);
    dev->lpVtbl->CreateCommandQueue(dev, &qd, &IID_ID3D12CommandQueue, (void**)&q);
    hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV; hd.NumDescriptors = N; dev->lpVtbl->CreateDescriptorHeap(dev, &hd, &IID_ID3D12DescriptorHeap, (void**)&heap);
    inc = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    for (int i = 0; i < N; i++) dev->lpVtbl->CreateCommandAllocator(dev, D3D12_COMMAND_LIST_TYPE_DIRECT, &IID_ID3D12CommandAllocator, (void**)&al[i]);
    dev->lpVtbl->CreateCommandList(dev, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, al[0], NULL, &IID_ID3D12GraphicsCommandList, (void**)&cl); cl->lpVtbl->Close(cl);
    dev->lpVtbl->CreateFence(dev, 0, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void**)&fence); ev = CreateEventA(NULL, FALSE, FALSE, NULL);
    mode(0); mode(1);
    { HRESULT rr = dev->lpVtbl->GetDeviceRemovedReason(dev); printf("device removed reason 0x%08lX\n", rr); CHECK(rr == S_OK, "device"); }
    if (iq) {
        UINT64 n = iq->lpVtbl->GetNumStoredMessages(iq), bad = 0;
        for (UINT64 m = 0; m < n; m++) { SIZE_T len = 0; D3D12_MESSAGE* msg; iq->lpVtbl->GetMessage(iq, m, NULL, &len); msg = (D3D12_MESSAGE*)malloc(len);
            iq->lpVtbl->GetMessage(iq, m, msg, &len); if (msg->Severity <= D3D12_MESSAGE_SEVERITY_ERROR) { bad++; printf("debug: %.*s\n", (int)msg->DescriptionByteLength, msg->pDescription); } free(msg); }
        printf("debug layer messages %llu, errors %llu\n", n, bad); CHECK(bad == 0, "debug errors");
    }
    printf("%s\n", g_fail ? "FAIL" : "PASS");
    return g_fail != 0;
}
