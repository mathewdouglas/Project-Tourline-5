/* The real rsx_vrr.h on fake COM objects (vrr_policy.py). gen_backend.inc is cut from rsx_d3d12_backend.c by the
 * driver: swap_present, both Present sites and fg_present_extra as they are built. The baseline below is the sequence
 * shipped before RSX_VRR (runtime 31ea37e5), written out; the first version of this test ran that source itself. */
#define COBJMACROS
#define CINTERFACE
#include <windows.h>
#include <initguid.h>
#include <dxgi1_6.h>
#include <stdio.h>
#include <string.h>
#include "rsx_vrr.h"

static int g_checks, g_fail;
#define CHECK(c) do { g_checks++; if (!(c)) { g_fail++; printf("FAIL %s:%d %s\n", __FUNCTION__, __LINE__, #c); } } while (0)

/* ---- fakes ---- */
typedef struct { UINT sync, flags; } Call;
static Call g_calls[64]; static int g_n;
static HRESULT g_present_hr[8]; static int g_present_i;   /* scripted results, then S_OK */
static BOOL g_full; static HRESULT g_full_hr; static int g_full_asked;
static HRESULT STDMETHODCALLTYPE f_present(IDXGISwapChain3* s, UINT sync, UINT flags)
{
    (void)s; g_calls[g_n].sync = sync; g_calls[g_n].flags = flags; g_n++;
    return g_present_i < 8 ? g_present_hr[g_present_i++] : S_OK;
}
static HRESULT STDMETHODCALLTYPE f_full(IDXGISwapChain3* s, BOOL* f, IDXGIOutput** o) { (void)s; (void)o; g_full_asked++; *f = g_full; return g_full_hr; }
static IDXGISwapChain3Vtbl g_scv; static IDXGISwapChain3 g_sc = { &g_scv };

static HRESULT g_qi_hr, g_feat_hr; static BOOL g_feat; static int g_qi_n, g_feat_n, g_rel_n, g_feat_id, g_feat_size;
static HRESULT g_create_hr[4]; static UINT g_create_flags[4]; static int g_create_n;
static IDXGIFactory5Vtbl g_f5v; static IDXGIFactory5 g_f5 = { &g_f5v };
static ULONG STDMETHODCALLTYPE f5_release(IDXGIFactory5* f) { (void)f; g_rel_n++; return 0; }
static HRESULT STDMETHODCALLTYPE f5_check(IDXGIFactory5* f, DXGI_FEATURE id, void* d, UINT n)
{ (void)f; g_feat_n++; g_feat_id = id; g_feat_size = (int)n; *(BOOL*)d = g_feat; return g_feat_hr; }
static HRESULT STDMETHODCALLTYPE f4_qi(IDXGIFactory4* f, REFIID id, void** o)
{ (void)f; g_qi_n++; CHECK(IsEqualIID(id, &IID_IDXGIFactory5)); *o = SUCCEEDED(g_qi_hr) ? (void*)&g_f5 : NULL; return g_qi_hr; }
static HRESULT STDMETHODCALLTYPE f4_create(IDXGIFactory4* f, IUnknown* q, HWND h, const DXGI_SWAP_CHAIN_DESC1* d,
    const DXGI_SWAP_CHAIN_FULLSCREEN_DESC* fd, IDXGIOutput* r, IDXGISwapChain1** o)
{
    (void)f; (void)q; (void)h; CHECK(!fd && !r);
    g_create_flags[g_create_n] = d->Flags;
    { HRESULT hr = g_create_hr[g_create_n++]; *o = SUCCEEDED(hr) ? (IDXGISwapChain1*)&g_sc : NULL; return hr; }
}
static IDXGIFactory4Vtbl g_f4v; static IDXGIFactory4 g_f4 = { &g_f4v };

static void reset(void)
{
    g_n = g_present_i = g_full_asked = g_qi_n = g_feat_n = g_rel_n = g_create_n = 0;
    memset(g_present_hr, 0, sizeof g_present_hr); memset(g_create_hr, 0, sizeof g_create_hr);
    g_full = FALSE; g_full_hr = S_OK; g_qi_hr = g_feat_hr = S_OK; g_feat = TRUE;
}
static RsxVrr make(int on)
{
    RsxVrr v; IDXGISwapChain1* sc = NULL; DXGI_SWAP_CHAIN_DESC1 d = {0};
    reset(); _putenv(on ? "RSX_VRR=1" : "RSX_VRR="); d.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    rsx_vrr_init(&v, &g_f4); CHECK(rsx_vrr_create_chain(&v, &g_f4, NULL, NULL, &d, &sc) == S_OK && sc);
    g_n = 0;
    return v;
}

/* ---- the shipped frame, taken from the backend source ---- */
static RsxVrr s_vrr;
static volatile LONG s_vrr_status;
static struct { IDXGISwapChain3* swap_chain; unsigned long long frame_count; } s_d3d = { &g_sc, 0 };
static struct { void* out[3]; void* real_copy; float last_dt_ms; } s_fg;
static int s_device_lost, s_psync;
volatile double g_rsx_gpu_ms_last;
enum { FAIL_TEST_PRESENT = 2, FAIL_TEST_TEARING = 4 };
static int g_test_tearing, g_test_asked;      /* RSX_FAIL_TEST=tearing is armed; fires once */
static int fail_test_due(int op) { if (op != FAIL_TEST_TEARING) return 0; g_test_asked++; if (!g_test_tearing) return 0; g_test_tearing = 0; return 1; }
static void fg_present_resource(void* src, UINT sync_interval, int fg_gen);
static void seq_present(void) {}              /* a diagnostic of the picture order */
#include "gen_backend.inc"     /* vrr_publish, rsx_d3d12_vrr_status, swap_present, fg_present_extra, first_present, resource_present */
static void fg_present_resource(void* src, UINT sync_interval, int fg_gen) { (void)src; resource_present(sync_interval, fg_gen); }
static HRESULT frame(int fg_gen)
{
    const HRESULT hr = first_present(fg_gen);
    if (fg_gen > 0) fg_present_extra(fg_gen, (UINT)s_psync);
    return hr;
}
/* v: run the integrated code with this state; NULL: the sequence shipped before RSX_VRR. */
static int run(RsxVrr* v, int gen, Call* out)
{
    g_n = 0;
    if (v) { s_vrr = *v; vrr_publish(0); frame(gen); *v = s_vrr; }   /* publish: as creation does */
    else {
        g_sc.lpVtbl->Present(&g_sc, gen > 0 ? 0u : (UINT)s_psync, 0);
        for (int k = 1; k < gen; k++) g_sc.lpVtbl->Present(&g_sc, 0, 0);
        if (gen > 0) g_sc.lpVtbl->Present(&g_sc, (UINT)s_psync, 0);
    }
    memcpy(out, g_calls, sizeof(Call) * g_n); return g_n;
}

static void t_parity(void)
{
    static const int gens[] = { 0, 1, 2, 3 };
    for (int psync = 0; psync <= 1; psync++) for (int gi = 0; gi < 4; gi++) for (int mode = 0; mode < 7; mode++) {
        const int gen = gens[gi]; Call a[8], b[8]; int na, nb;
        RsxVrr v = make(mode != 0);                   /* 0 off */
        if (mode == 1) v.supported = v.flagged = 0;   /* 1 unsupported */
        if (mode == 2) v.latched_off = 1;             /* 2 fallback */
        if (mode == 3) g_full = TRUE;                 /* 3 exclusive */
        if (mode == 4) g_full_hr = E_FAIL;            /* 4 state unknown */
        if (mode == 5) v.flagged = 0;                 /* 5 supported, chain not flagged; 6 = on */
        s_psync = psync; g_test_asked = 0;
        na = run(NULL, gen, a); nb = run(&v, gen, b);
        CHECK(na == nb && na == (gen ? gen + 1 : 1));
        if (mode == 6 && gen == 0) {
            CHECK(b[0].sync == 0 && b[0].flags == DXGI_PRESENT_ALLOW_TEARING);
        } else {
            CHECK(!memcmp(a, b, sizeof(Call) * na));
            for (int i = 0; i < nb; i++) CHECK(b[i].flags == 0);
        }
        for (int i = 0; i < nb; i++) CHECK(!(b[i].flags & DXGI_PRESENT_ALLOW_TEARING) || (b[i].sync == 0 && v.flagged));
        if (mode == 0) CHECK(g_full_asked == 0 && g_qi_n == 0 && g_create_flags[0] == 0 && g_test_asked == 0);
        CHECK(rsx_d3d12_vrr_status() == (mode == 0 ? 0 : mode == 1 ? 1 : mode == 5 ? 2 : mode == 2 ? 5 : gen ? 4 : 3));
    }
}
static void t_query(void)
{
    RsxVrr v = make(0); CHECK(!v.requested && !v.flagged && g_qi_n == 0);
    v = make(1); CHECK(v.supported && v.flagged && g_create_flags[0] == DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING && g_rel_n == 1);
    CHECK(g_feat_id == DXGI_FEATURE_PRESENT_ALLOW_TEARING && g_feat_size == sizeof(BOOL) && g_create_n == 1);
    reset(); g_qi_hr = E_NOINTERFACE; rsx_vrr_init(&v, &g_f4); CHECK(!v.supported && v.query_hr == E_NOINTERFACE && g_feat_n == 0);
    reset(); g_feat_hr = DXGI_ERROR_INVALID_CALL; rsx_vrr_init(&v, &g_f4); CHECK(!v.supported && g_rel_n == 1);  /* TRUE written, call failed */
    reset(); g_feat = FALSE; rsx_vrr_init(&v, &g_f4); CHECK(!v.supported && v.query_hr == S_OK && g_rel_n == 1);
    { const char* bad[] = { "RSX_VRR=0", "RSX_VRR=", "RSX_VRR=10", "RSX_VRR=on", "RSX_VRR=-1" };
      for (int i = 0; i < 5; i++) { reset(); _putenv(bad[i]); rsx_vrr_init(&v, &g_f4); CHECK(!v.requested && g_qi_n == 0); } }
}
static void t_create(void)
{
    static const struct { HRESULT hr; int retry; } c[] = {
        { DXGI_ERROR_INVALID_CALL, 1 }, { E_INVALIDARG, 1 }, { DXGI_ERROR_UNSUPPORTED, 1 },
        { DXGI_ERROR_DEVICE_REMOVED, 0 }, { DXGI_ERROR_DEVICE_RESET, 0 }, { DXGI_ERROR_DEVICE_HUNG, 0 }, { E_OUTOFMEMORY, 0 }, { E_ACCESSDENIED, 0 } };
    for (int i = 0; i < 8; i++) {
        RsxVrr v; IDXGISwapChain1* sc = NULL; DXGI_SWAP_CHAIN_DESC1 d = {0}, before; HRESULT hr;
        d.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD; d.Flags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT; before = d;
        reset(); _putenv("RSX_VRR=1"); rsx_vrr_init(&v, &g_f4);
        g_create_hr[0] = c[i].hr;
        hr = rsx_vrr_create_chain(&v, &g_f4, NULL, NULL, &d, &sc);
        CHECK(g_create_n == (c[i].retry ? 2 : 1) && !v.flagged && v.create_hr == c[i].hr && !memcmp(&d, &before, sizeof d));
        CHECK(g_create_flags[0] == (before.Flags | DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING));
        if (c[i].retry) { CHECK(hr == S_OK && sc && g_create_flags[1] == before.Flags);
                          g_n = 0; rsx_vrr_present(&v, &g_sc, 1, 0, NULL); CHECK(g_calls[0].sync == 1 && g_calls[0].flags == 0); }
        else CHECK(hr == c[i].hr && !sc);
    }
    {   /* both creations refused: the second error reaches the caller */
        RsxVrr v; IDXGISwapChain1* sc = NULL; DXGI_SWAP_CHAIN_DESC1 d = {0}; d.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        reset(); rsx_vrr_init(&v, &g_f4); g_create_hr[0] = E_INVALIDARG; g_create_hr[1] = E_ACCESSDENIED;
        CHECK(rsx_vrr_create_chain(&v, &g_f4, NULL, NULL, &d, &sc) == E_ACCESSDENIED && g_create_n == 2 && !v.flagged);
    }
    {   /* not a flip model: never flagged */
        RsxVrr v; IDXGISwapChain1* sc = NULL; DXGI_SWAP_CHAIN_DESC1 d = {0}; d.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
        reset(); rsx_vrr_init(&v, &g_f4);
        CHECK(rsx_vrr_create_chain(&v, &g_f4, NULL, NULL, &d, &sc) == S_OK && g_create_n == 1 && g_create_flags[0] == 0 && !v.flagged);
    }
    {   /* off and it fails: one attempt */
        RsxVrr v; IDXGISwapChain1* sc = NULL; DXGI_SWAP_CHAIN_DESC1 d = {0}; d.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        reset(); _putenv("RSX_VRR="); rsx_vrr_init(&v, &g_f4); g_create_hr[0] = DXGI_ERROR_INVALID_CALL;
        CHECK(rsx_vrr_create_chain(&v, &g_f4, NULL, NULL, &d, &sc) == DXGI_ERROR_INVALID_CALL && g_create_n == 1);
    }
}
static void t_present(void)
{
    for (UINT psync = 0; psync <= 1; psync++) {
        RsxVrrPresent i; RsxVrr v = make(1);                              /* refused, retry works */
        g_present_hr[0] = DXGI_ERROR_INVALID_CALL;
        CHECK(rsx_vrr_present(&v, &g_sc, psync, 0, &i) == S_OK);
        CHECK(g_n == 2 && g_calls[0].flags == DXGI_PRESENT_ALLOW_TEARING && g_calls[0].sync == 0 && g_calls[1].sync == psync && g_calls[1].flags == 0);
        CHECK(i.retried && i.first_hr == DXGI_ERROR_INVALID_CALL && v.latched_off && v.refused_hr == DXGI_ERROR_INVALID_CALL);
        g_n = g_full_asked = 0;                                           /* never again */
        for (int k = 0; k < 5; k++) rsx_vrr_present(&v, &g_sc, psync, 0, NULL);
        CHECK(g_n == 5 && g_full_asked == 0); for (int k = 0; k < 5; k++) CHECK(g_calls[k].flags == 0 && g_calls[k].sync == psync);

        v = make(1); g_present_hr[0] = DXGI_ERROR_INVALID_CALL; g_present_hr[1] = DXGI_ERROR_INVALID_CALL;   /* retry fails too */
        CHECK(rsx_vrr_present(&v, &g_sc, psync, 0, &i) == DXGI_ERROR_INVALID_CALL && g_n == 2 && v.latched_off);
        v = make(1); g_present_hr[0] = DXGI_ERROR_INVALID_CALL; g_present_hr[1] = DXGI_ERROR_DEVICE_REMOVED;
        CHECK(rsx_vrr_present(&v, &g_sc, psync, 0, &i) == DXGI_ERROR_DEVICE_REMOVED && g_n == 2);
        v = make(1); g_present_hr[0] = DXGI_ERROR_INVALID_CALL; g_present_hr[1] = DXGI_STATUS_OCCLUDED;
        CHECK(rsx_vrr_present(&v, &g_sc, psync, 0, &i) == DXGI_STATUS_OCCLUDED && g_n == 2);
    }
    {   /* nothing else is retried or latched */
        static const HRESULT h[] = { DXGI_ERROR_DEVICE_REMOVED, DXGI_ERROR_DEVICE_RESET, DXGI_ERROR_DEVICE_HUNG, DXGI_ERROR_DRIVER_INTERNAL_ERROR,
                                     E_OUTOFMEMORY, E_INVALIDARG, DXGI_STATUS_OCCLUDED, DXGI_STATUS_MODE_CHANGED, S_OK };
        for (int k = 0; k < 9; k++) {
            RsxVrr v = make(1); RsxVrrPresent i; g_present_hr[0] = h[k];
            CHECK(rsx_vrr_present(&v, &g_sc, 1, 0, &i) == h[k] && g_n == 1 && !i.retried && !v.latched_off);
            g_n = 0; rsx_vrr_present(&v, &g_sc, 1, 0, NULL); CHECK(g_calls[0].flags == DXGI_PRESENT_ALLOW_TEARING);
        }
    }
    {   /* a plain Present that fails INVALID_CALL is not retried (off; on with generated frames) */
        RsxVrr v = make(0); g_present_hr[0] = DXGI_ERROR_INVALID_CALL;
        CHECK(rsx_vrr_present(&v, &g_sc, 1, 0, NULL) == DXGI_ERROR_INVALID_CALL && g_n == 1 && !v.latched_off);
        v = make(1); g_present_hr[0] = DXGI_ERROR_INVALID_CALL;
        CHECK(rsx_vrr_present(&v, &g_sc, 1, 3, NULL) == DXGI_ERROR_INVALID_CALL && g_n == 1 && !v.latched_off);
    }
    {   /* exclusive, then back to a window; generated frames, then none */
        RsxVrr v = make(1); g_full = TRUE; rsx_vrr_present(&v, &g_sc, 1, 0, NULL);
        g_full = FALSE; rsx_vrr_present(&v, &g_sc, 1, 0, NULL);
        rsx_vrr_present(&v, &g_sc, 0, 1, NULL); rsx_vrr_present(&v, &g_sc, 1, 0, NULL);
        CHECK(g_calls[0].flags == 0 && g_calls[0].sync == 1 && g_calls[1].flags && g_calls[2].flags == 0 && g_calls[3].flags);
    }
}

static void t_integrated(void)
{
    Call c[8];
    for (int psync = 0; psync <= 1; psync++) {
        RsxVrr v = make(1); s_psync = psync; g_test_tearing = 1;          /* injected refusal: generated frames first do not use it up */
        CHECK(run(&v, 2, c) == 3 && g_test_tearing && !v.latched_off);
        CHECK(run(&v, 0, c) == 1 && c[0].sync == (UINT)psync && c[0].flags == 0 && v.latched_off && !g_test_tearing && !v.test_refuse);
        CHECK(rsx_d3d12_vrr_status() == 5);
        g_test_asked = 0; CHECK(run(&v, 0, c) == 1 && c[0].flags == 0 && g_test_asked == 0);   /* latched: not asked again */
        v = make(1); g_present_hr[0] = DXGI_ERROR_DEVICE_HUNG; s_vrr = v; g_n = 0;
        CHECK(frame(0) == DXGI_ERROR_DEVICE_HUNG && g_n == 1 && !s_vrr.latched_off);
        v = make(1); g_present_hr[0] = DXGI_ERROR_INVALID_CALL; g_present_hr[1] = DXGI_STATUS_OCCLUDED; s_vrr = v; g_n = 0;
        CHECK(frame(0) == DXGI_STATUS_OCCLUDED && g_n == 2 && s_vrr.latched_off);
    }
    {   /* the injected refusal is for a tearing Present only */
        RsxVrr v = make(1); s_psync = 1; v.test_refuse = 1; g_full = TRUE;
        CHECK(run(&v, 0, c) == 1 && c[0].sync == 1 && !c[0].flags && !v.latched_off);
    }
    {   /* frame generation asked for but guarded to zero frames, then generating, then not: only the count decides */
        RsxVrr v = make(1); s_psync = 1;
        CHECK(run(&v, 0, c) == 1 && c[0].flags); CHECK(run(&v, 1, c) == 2 && !c[0].flags && !c[1].flags && c[0].sync == 0 && c[1].sync == 1);
        CHECK(run(&v, 0, c) == 1 && c[0].flags && rsx_d3d12_vrr_status() == 3);
    }
}

/* The export worker reads the status while the presentation path changes it. Only published values, and 5 is final. */
static volatile LONG g_stop, g_bad, g_seen[6], g_reads;
static DWORD WINAPI reader(LPVOID p)
{
    int last = -1; (void)p;
    while (!g_stop) {
        const int s = rsx_d3d12_vrr_status();
        if (s < 3 || s > 5 || (last == 5 && s != 5)) InterlockedIncrement(&g_bad);
        else InterlockedExchange(&g_seen[s], 1);
        last = s; InterlockedIncrement(&g_reads);
    }
    return 0;
}
static void t_status(void)
{
    HANDLE h[3]; RsxVrr v = make(1);
    s_psync = 1; s_vrr = v; vrr_publish(0);
    CHECK(rsx_d3d12_vrr_status() == 3);
    for (int i = 0; i < 3; i++) h[i] = CreateThread(NULL, 0, reader, NULL, 0, NULL);
    while (g_reads < 100) Sleep(0);
    for (int i = 0; i < 200000; i++) { g_n = 0; g_present_i = 8; frame(i & 1); }
    g_n = 0; g_present_i = 0; g_present_hr[0] = DXGI_ERROR_INVALID_CALL; frame(0);
    CHECK(rsx_d3d12_vrr_status() == 5);
    for (int i = 0; i < 1000; i++) { g_n = 0; g_present_i = 8; frame(i & 1); }
    Sleep(20); g_stop = 1; WaitForMultipleObjects(3, h, TRUE, 5000); for (int i = 0; i < 3; i++) CloseHandle(h[i]);
    CHECK(!g_bad && g_seen[3] && g_seen[4] && g_seen[5] && rsx_d3d12_vrr_status() == 5);
    /* a new chain starts over; off, unsupported and refused publish at creation */
    v = make(1); s_vrr = v; vrr_publish(0); CHECK(rsx_d3d12_vrr_status() == 3);
    v = make(0); s_vrr = v; vrr_publish(0); CHECK(rsx_d3d12_vrr_status() == 0); g_n = 0; frame(2); CHECK(rsx_d3d12_vrr_status() == 0);
    v = make(1); v.flagged = 0; s_vrr = v; vrr_publish(0); CHECK(rsx_d3d12_vrr_status() == 2); g_n = 0; frame(0); CHECK(rsx_d3d12_vrr_status() == 2);
    v.supported = 0; s_vrr = v; vrr_publish(0); CHECK(rsx_d3d12_vrr_status() == 1);
}

int main(void)
{
    g_scv.Present = f_present; g_scv.GetFullscreenState = f_full;
    g_f5v.Release = f5_release; g_f5v.CheckFeatureSupport = f5_check;
    g_f4v.QueryInterface = f4_qi; g_f4v.CreateSwapChainForHwnd = f4_create;
    t_parity(); t_query(); t_create(); t_present(); t_integrated(); t_status();
    printf("%s: %d checks, %d failed\n", g_fail ? "FAIL" : "PASS", g_checks, g_fail);
    return g_fail != 0;
}
