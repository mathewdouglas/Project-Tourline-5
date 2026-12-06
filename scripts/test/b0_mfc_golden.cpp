/*
 * Step B0 Golden Test: replays captured live W6 & W4 MFC operations through
 * SPU_MFC_FAST=0 (reference) vs SPU_MFC_FAST=1 (fast path) and asserts
 * bit-exact equality of 256 KiB Local Store, touched guest RAM, tag status,
 * atomic status, event status, and channel read return values.
 */
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include "runtime/spu/spu_context.h"

extern "C" {
uint8_t* vm_base = nullptr;
size_t ppu_vm_size = 1ULL << 32;
uint32_t g_ww_lo = 0, g_ww_hi = 0;
volatile int g_resv_store_active = 0;
volatile int g_barrier_sync_watch = 0;
void* g_active_ctx = nullptr;
void* g_ps3_pprof = nullptr;
volatile int g_sc_inflight = 0;
uint32_t g_spu_image_ls_start = 0, g_spu_image_span = 0, g_spu_image_src_ea = 0;
void* function_table = nullptr;
size_t function_table_count = 0;
const char* ppu_vfs_root = "";
uint32_t vm_read32(uint64_t a) { uint32_t v = 0; if (vm_base && a < 0xFFFFFFFCULL) { memcpy(&v, vm_base + a, 4); v = __builtin_bswap32(v); } return v; }
void vm_write32(uint64_t a, uint32_t v) { if (vm_base && a < 0xFFFFFFFCULL) { v = __builtin_bswap32(v); memcpy(vm_base + a, &v, 4); } }
void vm_write8(uint64_t a, uint8_t v) { if (vm_base && a < 0xFFFFFFFFULL) vm_base[a] = v; }
void ps3_ww_report_inline(uint32_t, uint32_t) {}
void ppu_resv_break_store(uint32_t, uint32_t) {}
void ppu_resv_register(void*) {}
void ppu_dump_guest_stack(void*, int) {}
void ppu_dump_bctrl_ring(void) {}
void ppu_guard_page(uint32_t) {}
uint32_t ppu_guest_caller(void) { return 0; }
int ppu_guest_callstack(uint32_t*, int) { return 0; }
void ppu_log_host_chain(void) {}
const char* ppu_prof_resolve_host(uintptr_t) { return ""; }
void lbp_breadcrumb_dump(void) {}
void ps3_gcm_pump_if_present(void) {}
void ps3_hle_register_ctx(void*) {}
uint32_t ps3_spu_image_source_ea(uint32_t) { return 0; }
uint64_t ps3_system_time_us(void) { return 0; }

void spu_wrch(spu_context* ctx, uint32_t channel, u128 value);
u128 spu_rdch(spu_context* ctx, uint32_t channel);
void spu_b0_set_fast(int on);
extern __declspec(thread) int g_s2b_tls_wid;
}

static LONG CALLBACK fault_commit(EXCEPTION_POINTERS* ep)
{
    const EXCEPTION_RECORD* er = ep->ExceptionRecord;
    if (er->ExceptionCode != EXCEPTION_ACCESS_VIOLATION || er->NumberParameters < 2)
        return EXCEPTION_CONTINUE_SEARCH;
    uintptr_t at = (uintptr_t)er->ExceptionInformation[1];
    if (!vm_base || at < (uintptr_t)vm_base || at >= (uintptr_t)vm_base + 0x100000000ULL)
        return EXCEPTION_CONTINUE_SEARCH;
    void* pg = (void*)(at & ~(uintptr_t)0xFFFF);
    if (VirtualAlloc(pg, 0x10000, MEM_COMMIT, PAGE_READWRITE))
        return EXCEPTION_CONTINUE_EXECUTION;
    return EXCEPTION_CONTINUE_SEARCH;
}

struct CapOp {
    uint32_t wid, ch, v, lsa, eal, size, tag, tag_mask;
    std::vector<uint8_t> data;
};

int main(int argc, char** argv)
{
    if (argc < 2) {
        fprintf(stderr, "Usage: b0_mfc_golden <capture.bin>\n");
        return 2;
    }
    FILE* f = fopen(argv[1], "rb");
    if (!f) { fprintf(stderr, "Cannot open %s\n", argv[1]); return 1; }

    std::vector<CapOp> ops;
    for (;;) {
        uint32_t hdr[8];
        if (fread(hdr, 4, 8, f) != 8) break;
        CapOp op;
        op.wid = hdr[0]; op.ch = hdr[1]; op.v = hdr[2];
        op.lsa = hdr[3]; op.eal = hdr[4]; op.size = hdr[5];
        op.tag = hdr[6]; op.tag_mask = hdr[7];
        if (op.ch == 21 && op.size > 0) {
            op.data.resize(op.size);
            if (fread(op.data.data(), 1, op.size, f) != op.size) break;
        }
        ops.push_back(std::move(op));
    }
    fclose(f);
    if (ops.empty()) { fprintf(stderr, "Empty capture file\n"); return 1; }

    vm_base = (uint8_t*)VirtualAlloc(nullptr, 1ULL << 32, MEM_RESERVE, PAGE_READWRITE);
    if (!vm_base) { fprintf(stderr, "VirtualAlloc failed\n"); return 1; }
    AddVectoredExceptionHandler(1, fault_commit);

    spu_context ctx_ref, ctx_fast;
    memset(&ctx_ref, 0, sizeof(ctx_ref));
    memset(&ctx_fast, 0, sizeof(ctx_fast));
    ctx_ref.ls = ctx_ref.ls_store;
    ctx_fast.ls = ctx_fast.ls_store;
    ctx_ref.image_id = 3;
    ctx_fast.image_id = 3;

    uint64_t n_w6 = 0, n_w4 = 0, n_get = 0, n_put = 0, n_tag = 0;
    uint64_t mismatches = 0;

    for (size_t i = 0; i < ops.size(); i++) {
        const CapOp& op = ops[i];
        if (op.wid == 6) n_w6++; else if (op.wid == 4) n_w4++;
        bool is_get = (op.ch == 21 && (op.v == 0x40 || op.v == 0x41 || op.v == 0x42));
        bool is_put = (op.ch == 21 && (op.v == 0x20 || op.v == 0x21 || op.v == 0x22));
        if (is_get) n_get++; else if (is_put) n_put++; else n_tag++;

        /* Seed identical initial state */
        ctx_ref.mfc_lsa = ctx_fast.mfc_lsa = op.lsa;
        ctx_ref.mfc_eah = ctx_fast.mfc_eah = 0;
        ctx_ref.mfc_eal = ctx_fast.mfc_eal = op.eal;
        ctx_ref.mfc_size = ctx_fast.mfc_size = op.size;
        ctx_ref.mfc_tag = ctx_fast.mfc_tag = op.tag;
        ctx_ref.mfc_tag_mask = ctx_fast.mfc_tag_mask = op.tag_mask;
        ctx_ref.atomic_stat = ctx_fast.atomic_stat = (uint32_t)(i & 1u);

        if (is_get && op.size > 0) {
            memcpy(vm_base + op.eal, op.data.data(), op.size);
            memset(ctx_ref.ls + op.lsa, 0xA5, op.size);
            memset(ctx_fast.ls + op.lsa, 0xA5, op.size);
        } else if (is_put && op.size > 0) {
            memcpy(ctx_ref.ls + op.lsa, op.data.data(), op.size);
            memcpy(ctx_fast.ls + op.lsa, op.data.data(), op.size);
            memset(vm_base + op.eal, 0x5A, op.size);
        }

        u128 val = {}; val._u32[0] = op.v;

        /* 1. Reference path (SPU_MFC_FAST=0) */
        spu_b0_set_fast(0);
        spu_wrch(&ctx_ref, op.ch, val);
        u128 r_tag_ref = spu_rdch(&ctx_ref, 24);
        u128 r_atm_ref = spu_rdch(&ctx_ref, 27);
        std::vector<uint8_t> ram_ref;
        if (is_put && op.size > 0) {
            ram_ref.assign(vm_base + op.eal, vm_base + op.eal + op.size);
            memset(vm_base + op.eal, 0x5A, op.size);
        }

        /* 2. Fast path (SPU_MFC_FAST=1, exercised on both W6 and W4 ops via tls_wid=6) */
        g_s2b_tls_wid = 6;
        spu_b0_set_fast(1);
        spu_wrch(&ctx_fast, op.ch, val);
        u128 r_tag_fast = spu_rdch(&ctx_fast, 24);
        u128 r_atm_fast = spu_rdch(&ctx_fast, 27);
        g_s2b_tls_wid = -1;

        /* Compare bit-for-bit */
        bool ok = true;
        if (is_get && op.size > 0 && memcmp(ctx_ref.ls + op.lsa, ctx_fast.ls + op.lsa, op.size) != 0) ok = false;
        if (is_put && op.size > 0 && memcmp(ram_ref.data(), vm_base + op.eal, op.size) != 0) ok = false;
        if (ctx_ref.mfc_tag_status != ctx_fast.mfc_tag_status) ok = false;
        if (ctx_ref.event_status != ctx_fast.event_status) ok = false;
        if (r_tag_ref._u32[0] != r_tag_fast._u32[0]) ok = false;
        if (r_atm_ref._u32[0] != r_atm_fast._u32[0]) ok = false;
        if (!ok) {
            mismatches++;
            if (mismatches <= 5) {
                fprintf(stderr, "MISMATCH at op %zu (wid=%u ch=%u v=0x%X lsa=0x%X eal=0x%X sz=%u)\n",
                        i, op.wid, op.ch, op.v, op.lsa, op.eal, op.size);
            }
        }
    }

    if (memcmp(ctx_ref.ls, ctx_fast.ls, SPU_LS_SIZE) != 0) {
        fprintf(stderr, "MISMATCH in final 256 KiB LS snapshot!\n");
        mismatches++;
    }

    printf("[B0-GOLDEN] ops=%zu (W6=%llu, W4=%llu | GET=%llu, PUT=%llu, WrTagUpdate=%llu) | mismatches=%llu -> %s\n",
           ops.size(), (unsigned long long)n_w6, (unsigned long long)n_w4,
           (unsigned long long)n_get, (unsigned long long)n_put, (unsigned long long)n_tag,
           (unsigned long long)mismatches, mismatches == 0 ? "PASS" : "FAIL");
    return mismatches == 0 ? 0 : 1;
}
