/*
 * Native whole-job AVX2 bytecode VM for GT5 01.04 W4 car-render SPU job (b0196FF40).
 * Hooked at func_00005340(w4_ctx); opt-in via GT5P_NATIVE_W4_VM=1 (=0 rollback).
 *
 * Contract: docs/w4-whole-job-contract.md
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "spu_context.h"

/* Opcode halfword lengths (matching b0196FF40 LS 0x10A00) */
static const uint8_t k_w4_op_hw[45] = {
    1, 0, 0, 0, 2, 2, 4, 4, 3, 4, 2, 3, 4, 7, 2, 2,
    2, 3, 2, 2, 3, 4, 2, 3, 10, 3, 4, 3, 2, 3, 1, 1,
    1, 1, 1, 1, 1, 1, 1, 1, 2, 1, 1, 2, 1
};

/* Bitmask of the 21 Monza opcodes supported by the native VM */
static const uint64_t k_w4_monza_mask =
    (1ULL << 0x00) | (1ULL << 0x04) | (1ULL << 0x07) | (1ULL << 0x08) |
    (1ULL << 0x09) | (1ULL << 0x0A) | (1ULL << 0x0C) | (1ULL << 0x0E) |
    (1ULL << 0x0F) | (1ULL << 0x13) | (1ULL << 0x14) | (1ULL << 0x18) |
    (1ULL << 0x19) | (1ULL << 0x1F) | (1ULL << 0x21) | (1ULL << 0x23) |
    (1ULL << 0x25) | (1ULL << 0x27) | (1ULL << 0x2A) | (1ULL << 0x2B) |
    (1ULL << 0x2C);

static inline uint32_t w4_rd32(const uint8_t* ls, uint32_t addr) {
    uint32_t v;
    memcpy(&v, ls + (addr & 0x3FFFCu), 4);
    return _byteswap_ulong(v);
}

static int w4_vm_enabled(void) {
    static int s_init = 0;
    static int s_on = 0;
    if (!s_init) {
        const char* e = getenv("GT5P_NATIVE_W4_VM");
        s_on = (e && e[0] == '1') ? 1 : 0;
        s_init = 1;
    }
    return s_on;
}

/* Pre-scan bytecode program at cmd_buf+2: returns opcode count (>0) if all
 * opcodes are in supported_mask and straight-line terminated by op 0x00. */
int gt5p_w4_vm_prescan(const uint8_t* ls, uint32_t cmd_buf, uint64_t supported_mask) {
    uint32_t pc = (cmd_buf + 2u) & 0x3FFFFu;
    for (int n = 0; n < 48; n++) {
        uint8_t op = ls[pc];
        if (op >= 45) return 0;
        if (((supported_mask >> op) & 1ULL) == 0) return 0;
        uint8_t hw = k_w4_op_hw[op];
        if (op == 0) return n + 1;
        if (hw == 0) return 0;
        pc = (pc + (uint32_t)hw * 2u) & 0x3FFFFu;
    }
    return 0;
}

/* Entry hook for b0196FF40 func_00005340(w4_ctx).
 * Returns 1 if handled natively, 0 to fall back untouched to lifted 0x05340. */
int gt5p_native_w4_vm(spu_context* ctx) {
    if (!w4_vm_enabled()) return 0;
    uint32_t w4_ctx = ctx->gpr[3]._u32[0] & 0x3FFF0u;
    uint32_t cmd_buf = w4_rd32(ctx->ls, w4_ctx + 0x1C0u);
    if (cmd_buf < 0x10000u || cmd_buf >= 0x3FF00u) return 0;
    int n_ops = gt5p_w4_vm_prescan(ctx->ls, cmd_buf, k_w4_monza_mask);
    if (n_ops <= 0) return 0;

    /* Milestone 1 shell: fall back cleanly until Milestone 2 modules are wired */
    return 0;
}
