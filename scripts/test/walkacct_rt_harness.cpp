/* Harness for scripts/test/walkacct.py section C: the private build's ACTUAL patched cellGcmSys.c.obj and
 * gt5p_walkacct.cpp.obj, linked with the candidate runtime library (unresolved symbols forced; the few the walk
 * touches are stubbed below), walk a synthetic FIFO in a host-reserved guest space against a fake backend.
 *   walkacct_rt_harness.exe full|parser|lock|park
 * Prints "EFF ..." (guest-visible effects and backend call counts); the accounting dumps go to stderr. */
#include <windows.h>
#include <intrin.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "rsx_commands.h"
#include "gt5p_walkacct_core.h"
extern "C" {
__declspec(thread) void* g_active_ctx;
uint8_t* vm_base;
int g_resv_store_active = 0;
uint32_t g_ww_lo = 0, g_ww_hi = 0;
uint32_t ppu_vm_size = 0xF0000000u;
uint32_t g_sc_inflight[4096];
uint32_t g_barrier_sync_watch = 0;
void* volatile g_ps3_pprof = 0;
uint32_t g_spu_image_src_ea, g_spu_image_ls_start, g_spu_image_span;
uint32_t vm_read32(uint64_t a) { uint32_t v; memcpy(&v, vm_base + (uint32_t)a, 4); return _byteswap_ulong(v); }
void vm_write32(uint64_t a, uint32_t v) { v = _byteswap_ulong(v); memcpy(vm_base + (uint32_t)a, &v, 4); }
void vm_write8(uint64_t a, uint8_t v) { vm_base[(uint32_t)a] = v; }
uint64_t ps3_system_time_us(void) { return GetTickCount64() * 1000ull; }
void ps3_gcm_pump_if_present(void) {}
void gt5p_wa_walk_begin(void);
void gt5p_wa_walk_end(void);
void gt5p_wa_sw(int cat);
void cellGcm_rsx_process_fifo(void);
typedef u32 (*GA)(u32, u32);
typedef void (*GW)(u32, u32);
u32 cellGcmSetupContext(u32 ctx_out_addr, u32 cmdSize, u32 ioSize, u32 ioAddress, GA galloc, GW gwrite32);
extern uint32_t ppu_hle_inject_base;
}
static void w32(u32 ea, u32 v) { v = _byteswap_ulong(v); memcpy(vm_base + ea, &v, 4); }
static u32 r32(u32 ea) { u32 v; memcpy(&v, vm_base + ea, 4); return _byteswap_ulong(v); }
static u32 s_bump = 0x30300000u;
static u32 galloc(u32 size, u32 align) { s_bump = (s_bump + align - 1) & ~(align - 1); u32 r = s_bump; s_bump += size; return r; }
static void spin(uint64_t n) { const uint64_t t = __rdtsc(); while (__rdtsc() - t < n) {} }
static rsx_backend B;
static volatile long n_clear, n_arr, n_ix, n_imm, n_state, n_tex, n_frame;
static void f_clear(void*, u32, u32, float, u8) { n_clear++; spin(20000); gt5p_wa_sw(WA_M_STATE); }
static void f_arr(void*, u32, u32, u32) { n_arr++; spin(30000); }
static void f_ix(void*, u32, u32, u32) { n_ix++; spin(30000); }
static void f_imm(void*, u32, const float (*)[4], u32) { n_imm++; }
static void f_state(void*, const rsx_state*) { n_state++; spin(2000); }
static void f_tex(void*, u32, const rsx_texture_state*) { n_tex++; spin(3000); }
static void f_frame(void*) { n_frame++; }
static void f_present(void*, u32) { n_frame++; }
static DWORD WINAPI other(void*) { gt5p_wa_sw(2); return 0; }

static u32 io_w;      /* FIFO write cursor (IO offset; IO 0 = EA 0x30000000) */
static void emit(u32 v) { w32(0x30000000u + io_w, v); io_w += 4; }
static u32 H(u32 subch, u32 m, u32 n) { return (n << 18) | (subch << 13) | m; }

int main(int argc, char** argv)
{
    const char* sc = argc > 1 ? argv[1] : "full";
    vm_base = (uint8_t*)VirtualAlloc(NULL, 0x100000000ull, MEM_RESERVE, PAGE_NOACCESS);
    if (!vm_base || !VirtualAlloc(vm_base + ppu_hle_inject_base, 0x100000, MEM_COMMIT, PAGE_READWRITE) ||
        !VirtualAlloc(vm_base + 0x30000000u, 0x400000, MEM_COMMIT, PAGE_READWRITE)) { printf("vm fail\n"); return 2; }
    B.clear = f_clear; B.draw_arrays = f_arr; B.draw_indexed = f_ix; B.draw_immediate = f_imm;
    B.set_render_target = f_state; B.set_viewport = f_state; B.set_blend = f_state; B.set_depth_stencil = f_state;
    B.set_color_mask = f_state; B.set_alpha_test = f_state; B.set_shader = f_state; B.set_vertex_attribs = f_state;
    B.bind_texture = f_tex; B.begin_frame = f_frame; B.end_frame = f_frame; B.present = f_present;
    rsx_set_backend(&B);
    const u32 ctx = galloc(8, 8);
    if (!cellGcmSetupContext(ctx, 0x10000, 0x200000, 0x30000000u, galloc, w32)) { printf("setup fail\n"); return 2; }
    io_w = 0;
    const int reps = !strcmp(sc, "lock") ? 0 : 50;
    for (int r = 0; r < reps; r++) {
        if (!strcmp(sc, "parser")) {               /* parser only: NOPs, a jump, a call/return */
            emit(0x00000100u); emit(0x00000100u);
            emit(0x20000000u | (io_w + 8)); emit(0x00000100u);
            const u32 sub = 0x100000u + (u32)r * 0x100u;
            emit(sub | 2u);
            w32(0x30000000u + sub, 0x00000100u); w32(0x30000000u + sub + 4, 0x00020000u);
            continue;
        }
        emit(H(0, 0x0324, 1)); emit(0x01010101u);                       /* color mask: state */
        emit(H(0, 0x1EFC, 5)); emit(0); emit(0x3F800000u); emit(0); emit(0); emit(0x3F800000u);  /* xconst run */
        emit(0x40000000u | H(0, 0x1F00, 4)); emit(1); emit(2); emit(3); emit(4);            /* xconst NI: scalar */
        emit(H(0, 0x1A00, 2)); emit(0x00100000u); emit(0x0001A529u);   /* texture offset/format */
        emit(H(0, 0x1740, 1)); emit(0x00000002u);                       /* vertex array format */
        emit(H(0, 0x1808, 1)); emit(5);                                 /* begin triangles */
        emit(H(0, 0x1814, 1)); emit((2u << 24) | 0);                    /* draw arrays 3 */
        emit(H(0, 0x1808, 1)); emit(0);                                 /* end */
        emit(H(0, 0x1D94, 1)); emit(0xF3u);                             /* clear surface */
        emit(0x00000100u);                                              /* NOP */
        emit(H(0, 0x64, 1)); emit(0x10u); emit(H(0, 0x6C, 1)); emit(0x1000u + (u32)r);  /* semaphore release */
        emit(H(0, 0x1800, 1)); emit((1u << 24) | 0x20u);                /* report */
        emit(H(1, 0x0324, 1)); emit(0x01010101u);                       /* subchannel 1 */
        const u32 sub = 0x100000u + (u32)r * 0x100u;                    /* call: xconst there, return */
        emit(sub | 2u);
        w32(0x30000000u + sub, H(0, 0x1EFC, 2)); w32(0x30000000u + sub + 4, 0); w32(0x30000000u + sub + 8, 0);
        w32(0x30000000u + sub + 12, 0x00020000u);
    }
    if (!strcmp(sc, "park")) emit(0xFFFFFFFFu);
    const u32 put = io_w;
    const u32 ctrl = ppu_hle_inject_base + 0x2000u;
    w32(ctrl, put);
    HANDLE h = CreateThread(nullptr, 0, other, nullptr, 0, nullptr); WaitForSingleObject(h, INFINITE);
    int walks = 0;
    for (int k = 0; k < 64; k++) {
        gt5p_wa_walk_begin(); cellGcm_rsx_process_fifo(); gt5p_wa_walk_end(); walks++;
        if (r32(ctrl + 4) == put) break;
    }
    if (!strcmp(sc, "park")) { gt5p_wa_walk_begin(); cellGcm_rsx_process_fifo(); gt5p_wa_walk_end(); walks++; }
    printf("EFF get=%08X put=%08X label=%08X clear=%ld arr=%ld ix=%ld state=%ld tex=%ld frame=%ld walks=%d\n", r32(ctrl + 4), put,
           r32(ppu_hle_inject_base + 0x10u), n_clear, n_arr, n_ix, n_state, n_tex, n_frame, walks);
    fflush(stdout);
    Sleep(350);
    return 0;
}
