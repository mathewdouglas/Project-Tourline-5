/* Harness for scripts/test/fkobs.py: the private build's ACTUAL patched cellGcmSys.c.obj and gt5p_fkobs.cpp.obj,
 * linked with the candidate runtime library (unresolved symbols forced; the few the walk touches are stubbed below),
 * walk a synthetic FIFO of the live m145 shape in a host-reserved guest space. Per repetition r:
 *   subchannel 3  NV3062 DMA x2 (main), format/pitch (pitch 0x400), destination offset (IO 0x300000)
 *   subchannel 5  NV308A point (x = 4 * (r % 4), y = 0), size out, size in; then four colour words, all r / 8
 *   fkobs_rt_harness.exe <reps>
 * Prints "EFF ..." (get/put, a checksum of the destination area); the observer prints to stderr. */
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
static u32 s_bump = 0x30380000u;
static u32 galloc(u32 size, u32 align) { s_bump = (s_bump + align - 1) & ~(align - 1); u32 r = s_bump; s_bump += size; return r; }
static rsx_backend B;
static u32 io_w;
static void emit(u32 v) { w32(0x30000000u + io_w, v); io_w += 4; }
static u32 H(u32 subch, u32 m, u32 n) { return (n << 18) | (subch << 13) | m; }

int main(int argc, char** argv)
{
    const int reps = argc > 1 ? atoi(argv[1]) : 48;
    vm_base = (uint8_t*)VirtualAlloc(NULL, 0x100000000ull, MEM_RESERVE, PAGE_NOACCESS);
    if (!vm_base || !VirtualAlloc(vm_base + ppu_hle_inject_base, 0x100000, MEM_COMMIT, PAGE_READWRITE) ||
        !VirtualAlloc(vm_base + 0x30000000u, 0x400000, MEM_COMMIT, PAGE_READWRITE)) { printf("vm fail\n"); return 2; }
    rsx_set_backend(&B);
    const u32 ctx = galloc(8, 8);
    if (!cellGcmSetupContext(ctx, 0x10000, 0x400000, 0x30000000u, galloc, w32)) { printf("setup fail\n"); return 2; }
    io_w = 0;
    for (int r = 0; r < reps; r++) {
        emit(H(3, 0x0184, 2)); emit(0xFEED0001u); emit(0xFEED0001u);
        emit(H(3, 0x0300, 2)); emit(0xA); emit(0x04000400u);
        emit(H(3, 0x030C, 1)); emit(0x300000u);
        emit(H(5, 0x0304, 3)); emit((u32)(r % 4) * 4u); emit(0x00010004u); emit(0x00010004u);
        const u32 v = (u32)r / 8u;
        emit(H(5, 0x0400, 4)); emit(v); emit(v); emit(v); emit(v);
    }
    const u32 put = io_w, ctrl = ppu_hle_inject_base + 0x2000u;
    w32(ctrl, put);
    for (int k = 0; k < 64 && r32(ctrl + 4) != put; k++) cellGcm_rsx_process_fifo();
    uint64_t sum = 1469598103934665603ull;
    for (u32 k = 0; k < 0x100u; k++) sum = (sum ^ vm_base[0x30300000u + k]) * 1099511628211ull;
    printf("EFF get=%08X put=%08X dst=%016llX\n", r32(ctrl + 4), put, (unsigned long long)sum);
    fflush(stdout);
    Sleep(350);                               /* one more dump after the work */
    return 0;
}
