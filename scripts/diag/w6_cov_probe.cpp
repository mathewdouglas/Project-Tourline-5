/*
 * Observation-only structural coverage of the native W6 pass
 * (src/gt5p_native_w6.h). Linked only into the scratch engine that
 * scripts/diag/w6_cov.py builds; never part of the normal build.
 *
 * GT5P_W6_COV=<start s>,<len ms>: in that window, for each workload 6 job,
 * classify the pass (recognition reads guest memory and nothing else), time the
 * lifted pass and the whole body, and write scratch/pv/w6cov.csv at the end.
 * Unset: every hook returns at once. No native pass, atomic or PUT is issued here.
 */
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "spu_context.h"
#include "gt5p_native_w6.h"
extern "C" {
extern uint8_t* vm_base;
int cellSpurs_cur_tid_wid(void);
void w6cov_body_start(spu_context* ctx);
void w6cov_body_end(spu_context* ctx);
void w6cov_pass_enter(spu_context* ctx);
void w6cov_pass_exit(spu_context* ctx);
}

namespace {
double g_start = -1, g_len = 0;
int64_t g_freq, g_t0;
std::atomic<int> g_state{-1}; /* -1 unread, 0 off, 1 armed, 2 closed */

int64_t now() { LARGE_INTEGER q; QueryPerformanceCounter(&q); return q.QuadPart; }

struct Row {
    int64_t body0, body1, pass0, pass1;
    int64_t rec; /* probe work inside the body span */
    uint32_t src_ea, desc_ea, desc_size, pass_ea, magic, instances, reads, bytes, changed, chg_ea, chg_n, fail_ea, fail_n;
    int16_t status, again; /* -1 = pass not reached */
    uint32_t hdr[4];
};
constexpr unsigned kCap = 16384; /* rows, about 2 MiB */
Row g_rows[kCap];
std::atomic<unsigned> g_n{0};
std::atomic<int> g_drop{0}, g_active{0};

struct Ev { uint32_t ea, n; uint64_t h; };
constexpr unsigned kEv = 2048;

bool readable(uint32_t ea, uint32_t n) {
    thread_local uint8_t ok[8192]; /* pages already seen committed and readable */
    if (n == 0 || ea + n - 1 < ea) return false;
    for (uint32_t p = ea >> 16; p <= (ea + n - 1) >> 16; ++p) {
        if (ok[p >> 3] >> (p & 7) & 1) continue;
        MEMORY_BASIC_INFORMATION m;
        if (!VirtualQuery(vm_base + ((size_t)p << 16), &m, sizeof m) || m.State != MEM_COMMIT ||
            (m.Protect & (PAGE_NOACCESS | PAGE_GUARD)))
            return false;
        ok[p >> 3] |= (uint8_t)(1 << (p & 7));
    }
    return true;
}

struct Mem : W6GuestMem {
    Ev* ev;
    unsigned n = 0;
    uint32_t fail_ea = 0, fail_n = 0;
    explicit Mem(Ev* e) : ev(e) {}
    bool read(uint32_t ea, void* dst, uint32_t sz) override {
        if (!readable(ea, sz)) { fail_ea = ea; fail_n = sz; return false; }
        std::memcpy(dst, vm_base + ea, sz);
        uint64_t h = 1469598103934665603ull;
        for (uint32_t i = 0; i < sz; ++i) h = (h ^ ((uint8_t*)dst)[i]) * 1099511628211ull;
        if (n < kEv) ev[n] = {ea, sz, h};
        ++n;
        return true;
    }
};

struct Tls {
    Row r;
    bool in = false, pass = false;
    unsigned na = 0;
    W6PassEntry en;
    Ev a[kEv], b[kEv];
    uint8_t ls[262144];
};
thread_local Tls* t_tls;

void write_out() {
    for (int i = 0; i < 2000 && g_active.load(); ++i) Sleep(1);
    FILE* f = fopen("scratch/pv/w6cov.csv", "w");
    if (!f) return;
    unsigned n = g_n.load();
    if (n > kCap) n = kCap;
    fprintf(f, "# qpc_freq %lld dropped %d\n", (long long)g_freq, g_drop.load());
    fprintf(f, "body0,body1,pass0,pass1,rec,src_ea,desc_ea,desc_size,pass_ea,status,again,instances,reads,bytes,magic,changed,chg_ea,chg_n,fail_ea,fail_n,h0,h1,h2,h3\n");
    for (unsigned i = 0; i < n; ++i) {
        const Row& r = g_rows[i];
        fprintf(f, "%lld,%lld,%lld,%lld,%lld,%08X,%08X,%u,%08X,%s,%s,%u,%u,%u,%08X,%u,%08X,%u,%08X,%u,%08X,%08X,%08X,%08X\n",
                (long long)(r.body0 - g_t0), (long long)(r.body1 - g_t0), (long long)(r.pass0 - g_t0), (long long)(r.pass1 - g_t0),
                (long long)r.rec, r.src_ea, r.desc_ea, r.desc_size, r.pass_ea,
                r.status < 0 ? "NO_PASS" : gt5p_native_w6_status_str((W6Status)r.status),
                r.again < 0 ? "-" : gt5p_native_w6_status_str((W6Status)r.again),
                r.instances, r.reads, r.bytes, r.magic, r.changed, r.chg_ea, r.chg_n, r.fail_ea, r.fail_n,
                r.hdr[0], r.hdr[1], r.hdr[2], r.hdr[3]);
    }
    fclose(f);
    fprintf(stderr, "[w6cov] wrote %u rows, dropped %d\n", n, g_drop.load());
}

DWORD WINAPI timer(void*) {
    FILETIME c, e, k, u, n; /* the start is counted from the process start */
    GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u);
    GetSystemTimeAsFileTime(&n);
    const double up = (double)((((uint64_t)n.dwHighDateTime << 32) | n.dwLowDateTime) - (((uint64_t)c.dwHighDateTime << 32) | c.dwLowDateTime)) / 1e4;
    if (g_start * 1000 > up) Sleep((DWORD)(g_start * 1000 - up));
    g_t0 = now();
    g_state.store(1);
    Sleep((DWORD)g_len);
    g_state.store(2);
    write_out();
    return 0;
}

bool armed() {
    const int s = g_state.load(std::memory_order_relaxed);
    if (s == -1) {
        int expect = -1;
        if (g_state.compare_exchange_strong(expect, 0)) {
            LARGE_INTEGER f;
            QueryPerformanceFrequency(&f);
            g_freq = f.QuadPart;
            const char* e = getenv("GT5P_W6_COV");
            if (e && sscanf(e, "%lf,%lf", &g_start, &g_len) == 2 && g_start >= 0 && g_len > 0 && g_len <= 2000)
                CloseHandle(CreateThread(NULL, 0, timer, NULL, 0, NULL));
        }
        return false;
    }
    return s == 1;
}
uint32_t be(const spu_context* c, uint32_t a) { return _byteswap_ulong(*(const uint32_t*)(c->ls + a)); }
} /* namespace */

void w6cov_body_start(spu_context* ctx) {
    Tls* t = t_tls;
    if (t) t->in = t->pass = false;
    if (!armed() || cellSpurs_cur_tid_wid() != 6) return;
    if (!t) t = t_tls = new Tls;
    Row& r = t->r;
    std::memset(&r, 0, sizeof r);
    r.status = r.again = -1;
    const uint32_t body = be(ctx, 0x1320u) & 0x3FFFFu;
    for (unsigned k = 0; k < 4u; ++k)
        if (ctx->resident_code[k].image_id && body >= ctx->resident_code[k].lsa &&
            body < ctx->resident_code[k].lsa + ctx->resident_code[k].size) { r.src_ea = ctx->resident_code[k].source_ea; break; }
    r.desc_ea = be(ctx, 0x12A4u);
    r.desc_size = (be(ctx, 0x12A0u) >> 16) & 511u;
    r.body0 = now();
    t->in = true;
}

void w6cov_pass_enter(spu_context* ctx) {
    Tls* t = t_tls;
    if (!t || !t->in || t->pass) return;
    const int64_t a = now();
    std::memcpy(t->ls, ctx->ls, sizeof t->ls);
    t->en.pass_ea = ctx->gpr[3]._u32[0];
    t->en.model_ls = ctx->gpr[4]._u32[0];
    t->en.mfc_tag = ctx->mfc_tag;
    Mem m(t->a);
    W6CompileStats st;
    Row& r = t->r;
    r.status = (int16_t)gt5p_native_w6_recognize(t->ls, t->en, m, &st);
    t->na = m.n;
    r.pass_ea = t->en.pass_ea;
    r.magic = be(ctx, t->en.model_ls & 0x3FFF0u);
    r.instances = st.instances_total;
    r.reads = st.guest_reads;
    r.bytes = st.guest_read_bytes;
    r.fail_ea = m.fail_ea;
    r.fail_n = m.fail_n;
    if (readable(r.pass_ea, 16))
        for (unsigned i = 0; i < 4; ++i) r.hdr[i] = _byteswap_ulong(*(const uint32_t*)(vm_base + r.pass_ea + 4 * i));
    t->pass = true;
    r.pass0 = now();
    r.rec = r.pass0 - a;
}

void w6cov_pass_exit(spu_context*) {
    Tls* t = t_tls;
    if (!t || !t->in || !t->pass || t->r.pass1) return;
    Row& r = t->r;
    r.pass1 = now();
    if (r.status == (int16_t)W6Status::kOk) { /* did anything the pass reads change while it ran? */
        Mem m(t->b);
        W6CompileStats st;
        r.again = (int16_t)gt5p_native_w6_recognize(t->ls, t->en, m, &st);
        const unsigned n = m.n < t->na ? m.n : t->na;
        for (unsigned i = 0; i < n && i < kEv; ++i)
            if (t->a[i].ea != t->b[i].ea || t->a[i].n != t->b[i].n || t->a[i].h != t->b[i].h) {
                if (!r.changed) { r.chg_ea = t->a[i].ea; r.chg_n = t->a[i].n; }
                ++r.changed;
            }
        if (m.n != t->na && !r.changed) r.changed = 0xFFFFu;
        r.rec += now() - r.pass1;
    }
}

void w6cov_body_end(spu_context*) {
    Tls* t = t_tls;
    if (!t || !t->in) return;
    t->in = false;
    t->r.body1 = now();
    ++g_active;
    if (g_state.load() == 1) {
        const unsigned i = g_n.fetch_add(1);
        if (i < kCap) g_rows[i] = t->r;
        else ++g_drop;
    }
    --g_active;
}
