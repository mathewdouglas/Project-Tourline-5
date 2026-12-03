/* Harness for scripts/test/subhist.py: the private build's ACTUAL patched cellGcmSys.c.obj and gt5p_subhist.cpp.obj,
 * linked with the candidate runtime library (unresolved symbols forced; the few the walk touches are stubbed below),
 * walk a synthetic FIFO in a host-reserved guest space against a fake backend. Per repetition:
 *   subchannel 0  SET_COLOR_MASK (fast path; the burst then peeks the next header, on subchannel 1, and stops)
 *   subchannel 1  NV0039 DMA in/out (2 words), then the 8-word transfer ending in BUFFER_NOTIFY: one real copy
 *                 (main memory, 64 bytes x 2 lines) from a per-repetition source to a per-repetition destination
 *   subchannel 2  a data-less header (count 0)
 *   subchannel 3  NV3062 format/pitch (2 words, incrementing), then pitch non-incrementing (3 words)
 *   subhist_rt_harness.exe <reps>
 * The runtime's own rsx_d3d12_before_guest_copy is linked; the test sets RSX_COPY_SNAP=0 so it returns at once.
 * Prints "EFF ..." (get/put, a checksum of every destination, backend call counts); the histogram goes to stderr. */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "rsx_commands.h"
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
static rsx_backend B;
static long n_state, n_other;
static void f_state(void*, const rsx_state*) { n_state++; }
static void f_frame(void*) { n_other++; }
static void f_present(void*, u32) { n_other++; }

static u32 io_w;      /* FIFO write cursor (IO offset; IO 0 = EA 0x30000000) */
static void emit(u32 v) { w32(0x30000000u + io_w, v); io_w += 4; }
static u32 H(u32 subch, u32 m, u32 n) { return (n << 18) | (subch << 13) | m; }

int main(int argc, char** argv)
{
    const int reps = argc > 1 ? atoi(argv[1]) : 50;
    vm_base = (uint8_t*)VirtualAlloc(NULL, 0x100000000ull, MEM_RESERVE, PAGE_NOACCESS);
    if (!vm_base || !VirtualAlloc(vm_base + ppu_hle_inject_base, 0x100000, MEM_COMMIT, PAGE_READWRITE) ||
        !VirtualAlloc(vm_base + 0x30000000u, 0x400000, MEM_COMMIT, PAGE_READWRITE)) { printf("vm fail\n"); return 2; }
    B.set_render_target = f_state; B.set_viewport = f_state; B.set_blend = f_state; B.set_depth_stencil = f_state;
    B.set_color_mask = f_state; B.set_alpha_test = f_state; B.set_shader = f_state; B.set_vertex_attribs = f_state;
    B.begin_frame = f_frame; B.end_frame = f_frame; B.present = f_present;
    rsx_set_backend(&B);
    const u32 ctx = galloc(8, 8);
    if (!cellGcmSetupContext(ctx, 0x10000, 0x400000, 0x30000000u, galloc, w32)) { printf("setup fail\n"); return 2; }
    for (u32 k = 0; k < 0x10000u; k += 4) w32(0x30200000u + k, 0x9E3779B9u * (k + 1));   /* copy sources */
    io_w = 0;
    for (int r = 0; r < reps; r++) {
        const u32 src = 0x200000u + (u32)r * 0x100u, dst = 0x280000u + (u32)r * 0x100u;
        emit(H(0, 0x0324, 1)); emit(0x01010101u);
        emit(H(1, 0x0184, 2)); emit(0xFEED0001u); emit(0xFEED0001u);
        emit(H(1, 0x030C, 8)); emit(src); emit(dst); emit(64); emit(64); emit(64); emit(2); emit(0x101); emit(0);
        emit(H(2, 0x0184, 0));
        emit(H(3, 0x0300, 2)); emit(0xA); emit(0x01000100u);
        emit(0x40000000u | H(3, 0x0304, 3)); emit(1); emit(2); emit(3);
    }
    const u32 put = io_w;
    const u32 ctrl = ppu_hle_inject_base + 0x2000u;
    w32(ctrl, put);
    int walks = 0;
    for (int k = 0; k < 64; k++) {
        cellGcm_rsx_process_fifo(); walks++;
        if (r32(ctrl + 4) == put) break;
    }
    uint64_t sum = 1469598103934665603ull;
    for (u32 k = 0; k < (u32)reps * 0x100u; k++) sum = (sum ^ vm_base[0x30280000u + k]) * 1099511628211ull;
    int copied = 0;
    for (int r = 0; r < reps; r++)
        copied += !memcmp(vm_base + 0x30280000u + (u32)r * 0x100u, vm_base + 0x30200000u + (u32)r * 0x100u, 128);
    printf("EFF get=%08X put=%08X dst=%016llX copied=%d state=%ld other=%ld walks=%d\n", r32(ctrl + 4),
           put, (unsigned long long)sum, copied, n_state, n_other, walks);
    fflush(stdout);
    Sleep(350);                               /* one more histogram dump after the work */
    return 0;
}
