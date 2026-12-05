/* FIFO walk accounting (diagnostic; default off; private builds only, never in CMakeLists).
 *
 * Partitions the present thread's FIFO walk (walk_fifo in src/gt5p_present.cpp: cellGcm_rsx_process_fifo, including
 * its SRW lock) into nonoverlapping categories that sum to the walk's own interval: the calls the walk makes through
 * the renderer's backend table (rsx_get_backend(): draw_indexed, draw_arrays, draw_immediate, clear, the set_* state
 * calls, bind_texture, begin_frame/end_frame/present) and the residual (FIFO parsing, method handlers, the walker's
 * direct calls such as the blit/copy notes, report methods, and lock waits). Built only by
 * scripts/diag/walkacct_build.py, which compiles src/gt5p_present.cpp with -DGT5P_WALKACCT_BUILD (walk_fifo then calls
 * gt5p_wa_walk_begin/end) and this file. Switched on with GT5P_WALKACCT=1; unset, the hooks return at once and the
 * backend table is never touched.
 *
 * Cost per switch: one RDTSC and a few stores on the walker thread; no allocation, no lock, no OS call. Wrapped calls
 * from any other thread, or outside a walk, go straight to the original and are only counted.
 * Output: a separate thread prints cumulative counters every GT5P_WALKACCT_MS (default 1000) with UTC and TSC:
 * "[walkacct] unix_ms ... tsc ... walks ... walk_ticks ... other ... refused ... cmd_other ... <cat> <ticks> <calls> ...". scripts/diag/walkacct_read.py
 * differences them over clock-aligned windows. */
#include <windows.h>
#include <intrin.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gt5p_walkacct_core.h"
#include "rsx_commands.h"   /* has its own extern "C" guards */

extern "C" volatile int g_wa_on = 0;
static WaAcct s_a;
static volatile DWORD s_owner;
static rsx_backend s_orig;
static volatile LONG s_wrapped;

static inline bool mine() { return s_owner == GetCurrentThreadId() && s_a.cur != WA_OUTSIDE; }

#define WA_WRAP(cat, call)                                                          \
    do {                                                                            \
        if (!mine()) { InterlockedIncrement64((volatile LONG64*)&s_a.other_thread); call; return; } \
        const int _p = wa_enter(&s_a, cat, __rdtsc());                              \
        call;                                                                       \
        wa_leave(&s_a, _p, __rdtsc());                                              \
    } while (0)

static void w_begin_frame(void* u) { WA_WRAP(WA_FRAME, s_orig.begin_frame(u)); }
static void w_end_frame(void* u) { WA_WRAP(WA_FRAME, s_orig.end_frame(u)); }
static void w_present(void* u, u32 b) { WA_WRAP(WA_FRAME, s_orig.present(u, b)); }
static void w_set_rt(void* u, const rsx_state* s) { WA_WRAP(WA_STATE, s_orig.set_render_target(u, s)); }
static void w_set_vp(void* u, const rsx_state* s) { WA_WRAP(WA_STATE, s_orig.set_viewport(u, s)); }
static void w_set_blend(void* u, const rsx_state* s) { WA_WRAP(WA_STATE, s_orig.set_blend(u, s)); }
static void w_set_ds(void* u, const rsx_state* s) { WA_WRAP(WA_STATE, s_orig.set_depth_stencil(u, s)); }
static void w_set_cm(void* u, const rsx_state* s) { WA_WRAP(WA_STATE, s_orig.set_color_mask(u, s)); }
static void w_set_at(void* u, const rsx_state* s) { WA_WRAP(WA_STATE, s_orig.set_alpha_test(u, s)); }
static void w_set_sh(void* u, const rsx_state* s) { WA_WRAP(WA_STATE, s_orig.set_shader(u, s)); }
static void w_set_va(void* u, const rsx_state* s) { WA_WRAP(WA_STATE, s_orig.set_vertex_attribs(u, s)); }
static void w_clear(void* u, u32 f, u32 c, float d, u8 st) { WA_WRAP(WA_CLEAR, s_orig.clear(u, f, c, d, st)); }
static void w_draw_arrays(void* u, u32 p, u32 f, u32 n) { WA_WRAP(WA_DRAW_ARR, s_orig.draw_arrays(u, p, f, n)); }
static void w_draw_indexed(void* u, u32 p, u32 f, u32 n) { WA_WRAP(WA_DRAW_IX, s_orig.draw_indexed(u, p, f, n)); }
static void w_draw_imm(void* u, u32 p, const float (*pos)[4], u32 n) { WA_WRAP(WA_DRAW_IMM, s_orig.draw_immediate(u, p, pos, n)); }
static void w_bind_tex(void* u, u32 unit, const rsx_texture_state* t) { WA_WRAP(WA_TEX, s_orig.bind_texture(u, unit, t)); }

/* Swap each present entry for its wrapper, once, on the walker before its first walk. A NULL entry stays NULL (the
 * command layer tests for NULL), so behaviour differs only by the wrapper's own cost. */
static void wrap_backend(void)
{
    rsx_backend* b = rsx_get_backend();
    if (!b) return;
    s_orig = *b;
#define SWAP(f, w) if (b->f) b->f = w
    SWAP(begin_frame, w_begin_frame); SWAP(end_frame, w_end_frame); SWAP(present, w_present);
    SWAP(set_render_target, w_set_rt); SWAP(set_viewport, w_set_vp); SWAP(set_blend, w_set_blend);
    SWAP(set_depth_stencil, w_set_ds); SWAP(set_color_mask, w_set_cm); SWAP(set_alpha_test, w_set_at);
    SWAP(set_shader, w_set_sh); SWAP(set_vertex_attribs, w_set_va); SWAP(clear, w_clear);
    SWAP(draw_arrays, w_draw_arrays); SWAP(draw_indexed, w_draw_indexed); SWAP(draw_immediate, w_draw_imm);
    SWAP(bind_texture, w_bind_tex);
#undef SWAP
    MemoryBarrier();
    s_wrapped = 1;
    fprintf(stderr, "[walkacct] wrapped backend table %p on walker %lu\n", (void*)b, (unsigned long)GetCurrentThreadId());
}

extern "C" void gt5p_wa_walk_begin(void)
{
    if (!g_wa_on) return;
    if (!s_wrapped) { if (!rsx_get_backend()) return; s_owner = GetCurrentThreadId(); wrap_backend(); }
    if (s_owner != GetCurrentThreadId()) return;
    wa_walk_begin(&s_a, __rdtsc());
}
extern "C" void gt5p_wa_walk_end(void)
{
    if (!g_wa_on || !s_wrapped || s_owner != GetCurrentThreadId() || s_a.cur == WA_OUTSIDE) return;
    wa_walk_end(&s_a, __rdtsc());
}

/* Command-layer scopes (private compile of cellGcmSys.c, scripts/diag/walkacct_rt_patch.py). Plain calls with no
 * control flow at the call site, so the patched walk keeps its profile records (IR PGO hashes the CFG; a direct call
 * adds no edge). Off: one load and return. On another thread: counted only. At depth > 0 or outside a walk: refused
 * and counted. The clock is read only when the category changes. */
static volatile LONG64 s_cmd_other;
static inline void wa_sw_on(int cat)
{
    if (s_owner != GetCurrentThreadId()) { InterlockedIncrement64(&s_cmd_other); return; }
    const int c = wa_scope_check(&s_a, cat);
    if (c < 0) { s_a.refused++; return; }
    wa_scope_apply(&s_a, cat, c, c ? __rdtsc() : 0);
}
extern "C" void gt5p_wa_sw(int cat)
{
    if (!g_wa_on) return;
    if (cat <= WA_OUTSIDE || cat >= WA_N) cat = WA_RESIDUAL;
    wa_sw_on(cat);
}
extern "C" void gt5p_wa_pkt(uint32_t type, uint32_t subch, uint32_t method, uint32_t count)
{
    if (!g_wa_on) return;
    wa_sw_on(wa_packet_class(type, subch, method, count));
}
extern "C" void gt5p_wa_hdrp(const void* header)
{
    if (!g_wa_on) return;
    uint32_t w; memcpy(&w, header, 4);
    wa_sw_on(wa_header_class(_byteswap_ulong(w)));
}

namespace {
const char* const k_name[WA_N] = { "outside", "residual", "draw_ix", "draw_arr", "draw_imm", "clear", "state", "tex", "frame",
                                   "lock", "flip", "tail", "m_xconst", "m_xprog", "m_draw", "m_vtxarr", "m_vtximm", "m_tex",
                                   "m_frag", "m_surf", "m_sync", "m_report", "m_subch", "m_state" };
static_assert(sizeof(k_name) / sizeof(k_name[0]) == WA_N, "category names");
char s_buf[4096];
DWORD WINAPI dumper(void*)
{
    const char* e = getenv("GT5P_WALKACCT_MS");
    const DWORD ms = e && atoi(e) >= 100 ? (DWORD)atoi(e) : 1000;
    for (;;) {
        Sleep(ms);
        FILETIME ft; GetSystemTimePreciseAsFileTime(&ft);
        const double unix_ms = (((uint64_t)ft.dwHighDateTime << 32 | ft.dwLowDateTime) - 116444736000000000ull) / 1e4;
        const volatile WaAcct* a = &s_a;
        int o = snprintf(s_buf, sizeof s_buf, "[walkacct] unix_ms %.3f tsc %llu walks %llu walk_ticks %llu other %llu refused %llu cmd_other %llu",
                         unix_ms, (unsigned long long)__rdtsc(), (unsigned long long)a->walks,
                         (unsigned long long)a->walk_ticks, (unsigned long long)a->other_thread,
                         (unsigned long long)a->refused, (unsigned long long)s_cmd_other);
        for (int k = 1; k < WA_N; k++)
            o += snprintf(s_buf + o, sizeof s_buf - o, " %s %llu %llu", k_name[k], (unsigned long long)a->ticks[k],
                          (unsigned long long)a->calls[k]);
        s_buf[o++] = '\n';
        fwrite(s_buf, 1, (size_t)o, stderr); fflush(stderr);
    }
}
struct Start {
    Start()
    {
        const char* m = getenv("GT5P_WALKACCT");
        if (!m || !*m || !strcmp(m, "0")) return;
        if (strcmp(m, "1")) { fprintf(stderr, "[walkacct] invalid, off: GT5P_WALKACCT must be 0 or 1\n"); return; }
        g_wa_on = 1;
        fprintf(stderr, "[walkacct] on\n");
        HANDLE h = CreateThread(nullptr, 0, dumper, nullptr, 0, nullptr);
        if (h) { SetThreadDescription(h, L"walkacct-dump"); CloseHandle(h); }
    }
} g_start;
}
