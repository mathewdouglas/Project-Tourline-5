"""Stage A assembly gate + Stage B strict offline differential & guard tests for SPU_LS_DIRECT.

Compiles actual production lifted SPU functions (b0173BF00 0x17C38, 0x23AB0, 0x10BA8,
0x1E9E0; plus b0196FF40 0x08EE8 when captured real states exist) with real production
headers (spu_context.h, spu_helpers.h, spu_codegen_helpers.h) and exact production flags
in separate SPU_LS_DIRECT=0 (OFF) and SPU_LS_DIRECT=1 (ON) translation units.

Verifies:
  1. Stage A assembly gate: ls_ptr (0x40800) loads drop to 0, heuristic ctx_ld decreases
     on all 4 representative W6 functions; reports heuristic static estimates (Insns,
     Frame, ls_ptr, ctx_ld/st, xmm_sv, body rsp_ld/st [25-insn trim], jcc).
  2. LS addressing & aliasing corner cases: wrapped/masked/unaligned/last-quad (0x3FFF0)
     addresses, store-then-register-use, and intra-LS aliasing (lsa vs lsa + 0x40000).
  3. Strict bit-exact differential parity (OFF vs ON): all 128 GPRs, full 256 KB LS,
     pc/status/stop_code/image_id/int_enable/event_status/event_mask/host_depth/
     drain_ret_pc, logical trampoline target ID, external callback caller-visible state
     hashes (including callback mutations), and 0 NaN bit differences.
  4. Real captured game states (scratch/pv/blendstates/v0/state-*.bin on b0196FF40
     0x00008EE8) if present on disk.
  5. Probe-enabled (SPU_LS_NO_PROBES undefined) compile + watch-hook check under
     SPU_LS_DIRECT=1.
  6. Negative compile check: #define spu_register_function ... + -DSPU_LS_DIRECT=1
     fails at compile time with #error (protects FMA/audio wrappers).
  7. Release-enforced dispatch eligibility guard using a REAL SPU_LS_DIRECT=1 compiled
     TU + real spu_channels.c + spu_drain.c + spu_coherency.c:
       - eligible on default ctx->ls == ctx->ls_store (direct TU reads/writes ls_store),
       - pointer-backed image still runs on alternate ctx->ls != ctx->ls_store,
       - rejects BEFORE direct code executes on alternate ctx->ls across ALL 5 paths:
         spu_run_with_halt, spu_indirect_branch, nested spu_drain_call -> spu_drain_call_impl,
         inline SPU_DRAIN macro, and IRQ vector transition in spu_drain_call_impl.
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SPU_DIR = Path(os.environ.get("PS3RECOMP_DIR", str(ROOT / "scratch/runtime"))) / "runtime/spu"
INC_DIR = SPU_DIR.parents[1] / "include"
CLANG = shutil.which("clang-cl") or r"C:\Program Files\LLVM\bin\clang-cl.exe"
OBJDUMP = shutil.which("llvm-objdump") or r"C:\Program Files\LLVM\bin\llvm-objdump.exe"

PROD_CFLAGS = [
    "/DWIN32", "/D_WINDOWS", "/O2", "/Ob2", "/DNDEBUG", "/std:c17", "-MD",
    "/W3", "/utf-8", "/wd4244", "/wd4267", "/wd4146", "/wd4305", "/wd4018",
    "-msse4.1", "-D_CRT_SECURE_NO_WARNINGS", "-DSPU_CODEGEN_HELPERS", "-DSPU_LS_NO_PROBES",
]

W6_FUNCS = [
    "gt5p_b0173BF00_spu_func_00017C38",
    "gt5p_b0173BF00_spu_func_00023AB0",
    "gt5p_b0173BF00_spu_func_00010BA8",
    "gt5p_b0173BF00_spu_func_0001E9E0",
]


def extract_fn(src: str, fn_name: str) -> str:
    m = re.search(rf"(void {re.escape(fn_name)}\(spu_context\* ctx\)\s*\{{.*?\n\}})", src, re.S)
    if not m:
        raise RuntimeError(f"Function {fn_name} not found")
    return m.group(1)


def find_external_callees(fn_bodies: list[str], defined: set[str]) -> list[str]:
    callees = set()
    for body in fn_bodies:
        for m in re.finditer(r"\b(gt5p_[A-Za-z0-9_]+_spu_func_[0-9A-Fa-f]+)\(ctx\)", body):
            nm = m.group(1)
            if nm not in defined:
                callees.add(nm)
    return sorted(callees)


def parse_objdump_fns(dis: str) -> dict[str, list[str]]:
    out: dict[str, list[str]] = {}
    cur = None
    for l in dis.splitlines():
        m = re.match(r"^[0-9a-f]+ <(\S+)>:", l)
        if m:
            cur = m.group(1)
            out[cur] = []
        elif cur is not None and re.match(r"^\s+[0-9a-f]+:", l):
            out[cur].append(l)
    return out


def asm_stats(insns: list[str]) -> dict[str, int]:
    """Heuristic static regex estimates (NOT exact runtime memory-op counts)."""
    frame = 0
    for l in insns[:25]:
        mf = re.search(r"subq\t\$(0x[0-9a-f]+|\d+),\s*%rsp", l)
        if mf:
            frame = int(mf.group(1), 0)
            break
    ls_ptr = sum(1 for l in insns if "0x40800(" in l)
    ctx_st = sum(1 for l in insns if re.search(
        r"\t(movdqa|movaps|movl|movw|movb|movd)\t.*,\s*(?:0x[0-7]?[0-9a-f]{1,2})?\(%r(?:cx|si|di|bx|bp|8|9|10|11|12|13|14|15)\)", l))
    ctx_ld = sum(1 for l in insns if re.search(
        r"\t(movdqa|movaps|movl|addl|movzwl|movzbl)\t(?:0x[0-7]?[0-9a-f]{1,2})?\(%r(?:cx|si|di|bx|bp|8|9|10|11|12|13|14|15)\),", l))
    xmm_sv = sum(1 for l in insns if re.search(
        r"\t(movdqa|movaps|movapd)\t%xmm(?:[6-9]|1[0-5]),\s*0x[0-9a-f]+\(%rsp\)", l))
    jcc = sum(1 for l in insns if re.search(r"\t(je|jne|jg|jge|jl|jle|ja|jae|jb|jbe)\t", l))
    body = insns[25:-25] if len(insns) > 50 else []
    body_rsp_ld = sum(1 for l in body if re.search(r"\(%rsp\),", l))
    body_rsp_st = sum(1 for l in body if re.search(r",\s*(?:0x[0-9a-f]+)?\(%rsp\)", l))
    return dict(
        insns=len(insns), frame=frame, ls_ptr=ls_ptr, ctx_ld=ctx_ld, ctx_st=ctx_st,
        xmm_sv=xmm_sv, jcc=jcc, body_rsp_ld=body_rsp_ld, body_rsp_st=body_rsp_st,
    )


def make_tu_source(prefix: str, bodies: list[str], extra_callees: list[str], real_8ee8_body: str | None) -> str:
    lines = [
        '#include "spu_context.h"',
        '#include "spu_helpers.h"',
        "",
        "extern void test_callee_hook(spu_context* ctx, uint32_t tag);",
        "",
    ]
    all_local = list(W6_FUNCS)
    if real_8ee8_body:
        all_local.append("gt5p_b0196FF40_spu_func_00008EE8")
    for fn in all_local:
        lines.append(f"#define {fn} {prefix}_{fn}")
    for i, c in enumerate(extra_callees):
        lines.append(f"static void {prefix}_ext_{i}(spu_context* ctx) {{ test_callee_hook(ctx, {i+1}u); }}")
        lines.append(f"#define {c} {prefix}_ext_{i}")
    lines.append("")
    for fn in all_local:
        lines.append(f"void {fn}(spu_context* ctx);")
    lines.append("")
    # Map any TU-local/stub trampoline pointer back to a logical target ID for OFF-vs-ON equality
    lines.append(f"int {prefix}_logical_tramp_id(void (*fn)(spu_context*)) {{")
    lines.append("    if (!fn) return 0;")
    lines.append("    if (fn == spu_indirect_branch) return 1;")
    for i, fn in enumerate(all_local):
        lines.append(f"    if (fn == {prefix}_{fn}) return {100 + i};")
    for i in range(len(extra_callees)):
        lines.append(f"    if (fn == {prefix}_ext_{i}) return {200 + i};")
    lines.append("    return -1;")
    lines.append("}")
    lines.append("")
    lines.append(f"""
void {prefix}_ls_corner_cases(spu_context* ctx, uint32_t a0, uint32_t a1, uint32_t a2) {{
    u128 v0 = ctx->gpr[3];
    spu_ls_write128(ctx, a0, v0);
    ctx->gpr[4] = spu_ai(ctx->gpr[4], 7);
    u128 r0 = spu_ls_read128(ctx, a0 + 0x40000u);
    ctx->gpr[5] = spu_xor(r0, ctx->gpr[4]);

    spu_ls_write128(ctx, 0x3FFF7u, ctx->gpr[6]);
    u128 r_last = spu_ls_read128(ctx, 0xFFFFFFFDu);
    ctx->gpr[7] = spu_a(r_last, ctx->gpr[5]);

    spu_ls_write128(ctx, a1, ctx->gpr[8]);
    spu_ls_write128(ctx, a2, ctx->gpr[9]);
    ctx->gpr[10] = spu_ls_read128(ctx, a1);
    ctx->gpr[11] = spu_ls_read128(ctx, a2);
}}
""")
    for b in bodies:
        lines.append(b)
        lines.append("")
    if real_8ee8_body:
        lines.append(real_8ee8_body)
        lines.append("")
    return "\n".join(lines)


HARNESS_C = r"""
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include "spu_context.h"

SPU_THREAD_LOCAL void (*g_spu_trampoline_fn)(spu_context*) = NULL;
SPU_THREAD_LOCAL uint32_t g_spu_pch[8];
SPU_THREAD_LOCAL unsigned g_spu_pch_n = 0;
SPU_THREAD_LOCAL uint64_t g_spu_hops = 0;
SPU_THREAD_LOCAL uint32_t g_spu_recent[256];
SPU_THREAD_LOCAL uint32_t g_spu_recent_n = 0;
volatile int g_yz_lockstep_on = 0;
volatile int g_spu_tlc_fast = 0;
volatile int g_spu_fast = 1;
volatile int g_spu_any_direct_ls = 0;
int g_spu_drain_ret_fast = 1;
volatile int g_spu_chain_back = 1;
unsigned g_spu_stack_reset_n = 0;
void* volatile g_pm_flow_ctx = NULL;
int g_spu_ls_watch_n = 0;

void yz_lockstep_tick(spu_context* ctx) { (void)ctx; }
void spu_task_launch_check(spu_context* ctx, void* fn) { (void)ctx; (void)fn; }
void spu_enforce_direct_ls_slow(const spu_context* ctx, void (*fn)(spu_context*), const char* where) {
    (void)ctx; (void)fn; (void)where;
}
void spu_ls_watch_slow(uint32_t lsa, int is_write, const uint8_t* p, uint32_t pc, uint32_t lr) {
    (void)lsa; (void)is_write; (void)p; (void)pc; (void)lr;
}

typedef struct {
    uint32_t kind;
    uint32_t tag;
    uint32_t pc;
    uint32_t host_depth;
    int      image_id;
    uint64_t gpr_hash;
    uint64_t ls_hash;
} call_evt;

static call_evt s_log[2][64];
static int s_log_n[2];
static int s_cur_side = 0;
static int s_mutate_mode = 0;

static uint64_t fnv1a(const void* data, size_t n) {
    const uint8_t* p = (const uint8_t*)data;
    uint64_t h = 14695981039346656037ULL;
    for (size_t i = 0; i < n; ++i) { h ^= p[i]; h *= 1099511628211ULL; }
    return h;
}

static void record_evt(spu_context* ctx, uint32_t kind, uint32_t tag) {
    int n = s_log_n[s_cur_side];
    if (n < 64) {
        s_log[s_cur_side][n].kind = kind;
        s_log[s_cur_side][n].tag = tag;
        s_log[s_cur_side][n].pc = ctx->pc;
        s_log[s_cur_side][n].host_depth = ctx->host_depth;
        s_log[s_cur_side][n].image_id = ctx->image_id;
        s_log[s_cur_side][n].gpr_hash = fnv1a(ctx->gpr, sizeof(ctx->gpr));
        s_log[s_cur_side][n].ls_hash = fnv1a(ctx->ls_store, SPU_LS_SIZE);
        s_log_n[s_cur_side] = n + 1;
    }
}

void test_callee_hook(spu_context* ctx, uint32_t tag) {
    record_evt(ctx, 1u, tag);
    if (s_mutate_mode) {
        ctx->gpr[3]._u32[0] ^= 0xA55A1234u ^ tag;
        ctx->gpr[3]._u32[1] += 0x11111111u;
        ctx->gpr[1]._u32[0] = (ctx->gpr[1]._u32[0] & 0x3FFF0u);
        uint32_t off = (ctx->gpr[1]._u32[0] + 0x20u) & 0x3FFF0u;
        ctx->ls_store[off] ^= 0x5Au;
        ctx->ls_store[off + 15] ^= (uint8_t)tag;
        ctx->image_id = (ctx->image_id ^ 3);
    }
    ctx->pc = ctx->gpr[0]._u32[0];
}

void spu_indirect_branch(spu_context* ctx) { record_evt(ctx, 2u, ctx->pc); }
void spu_halt(spu_context* ctx) { record_evt(ctx, 4u, ctx->pc); }
void spu_drain_call_impl(spu_context* ctx, uint32_t return_pc) {
    record_evt(ctx, 3u, return_pc);
    g_spu_trampoline_fn = NULL;
    ctx->pc = return_pc;
    ctx->drain_ret_pc = 0;
}

extern int  off_logical_tramp_id(void (*)(spu_context*));
extern int  on_logical_tramp_id(void (*)(spu_context*));
extern void off_ls_corner_cases(spu_context*, uint32_t, uint32_t, uint32_t);
extern void on_ls_corner_cases(spu_context*, uint32_t, uint32_t, uint32_t);
extern void off_gt5p_b0173BF00_spu_func_00017C38(spu_context*);
extern void on_gt5p_b0173BF00_spu_func_00017C38(spu_context*);
extern void off_gt5p_b0173BF00_spu_func_00023AB0(spu_context*);
extern void on_gt5p_b0173BF00_spu_func_00023AB0(spu_context*);
extern void off_gt5p_b0173BF00_spu_func_00010BA8(spu_context*);
extern void on_gt5p_b0173BF00_spu_func_00010BA8(spu_context*);
extern void off_gt5p_b0173BF00_spu_func_0001E9E0(spu_context*);
extern void on_gt5p_b0173BF00_spu_func_0001E9E0(spu_context*);
#ifdef HAVE_REAL_8EE8
extern void off_gt5p_b0196FF40_spu_func_00008EE8(spu_context*);
extern void on_gt5p_b0196FF40_spu_func_00008EE8(spu_context*);
#endif

static uint64_t s_rng = 0x9E3779B97F4A7C15ULL;
static uint32_t xrand32(void) {
    uint64_t x = s_rng;
    x ^= x >> 12; x ^= x << 25; x ^= x >> 27;
    s_rng = x;
    return (uint32_t)((x * 0x2545F4914F6CDD1DULL) >> 32);
}

static void init_random_ctx(spu_context* ctx, int inject_nan) {
    memset(ctx, 0, sizeof(*ctx));
    ctx->ls = ctx->ls_store;
    ctx->image_id = 51;
    ctx->int_enable = 1;
    ctx->host_depth = 1;
    static const uint32_t special_fp[8] = {
        0x7FC00000u, 0xFFC00001u, 0x7F800001u, 0xFF800000u,
        0x80000000u, 0x00000001u, 0x3F800000u, 0xBF800000u
    };
    for (int i = 0; i < 128; ++i) {
        for (int w = 0; w < 4; ++w) {
            if (inject_nan && (xrand32() & 7u) == 0u)
                ctx->gpr[i]._u32[w] = special_fp[xrand32() & 7u];
            else
                ctx->gpr[i]._u32[w] = xrand32();
        }
    }
    ctx->gpr[1]._u32[0] = (0x2000u + (xrand32() & 0x38000u)) & 0x3FFF0u;
    for (size_t i = 0; i < SPU_LS_SIZE; i += 4) {
        uint32_t v = xrand32();
        memcpy(&ctx->ls_store[i], &v, 4);
    }
}

static int compare_ctx(const char* name, int idx, const spu_context* a, const spu_context* b,
                       int tid_a, int tid_b) {
    if (memcmp(a->gpr, b->gpr, sizeof(a->gpr)) != 0) {
        for (int r = 0; r < 128; ++r) {
            if (memcmp(&a->gpr[r], &b->gpr[r], 16) != 0) {
                fprintf(stderr, "FAIL %s #%d: gpr[%d] OFF=%08X:%08X:%08X:%08X ON=%08X:%08X:%08X:%08X\n",
                        name, idx, r,
                        a->gpr[r]._u32[0], a->gpr[r]._u32[1], a->gpr[r]._u32[2], a->gpr[r]._u32[3],
                        b->gpr[r]._u32[0], b->gpr[r]._u32[1], b->gpr[r]._u32[2], b->gpr[r]._u32[3]);
                return 0;
            }
        }
    }
    if (memcmp(a->ls_store, b->ls_store, SPU_LS_SIZE) != 0) {
        for (size_t i = 0; i < SPU_LS_SIZE; ++i) {
            if (a->ls_store[i] != b->ls_store[i]) {
                fprintf(stderr, "FAIL %s #%d: ls[0x%05zX] OFF=%02X ON=%02X\n",
                        name, idx, i, a->ls_store[i], b->ls_store[i]);
                return 0;
            }
        }
    }
    if (a->pc != b->pc || a->status != b->status || a->stop_code != b->stop_code ||
        a->image_id != b->image_id || a->int_enable != b->int_enable ||
        a->event_status != b->event_status || a->event_mask != b->event_mask ||
        a->host_depth != b->host_depth || a->drain_ret_pc != b->drain_ret_pc) {
        fprintf(stderr, "FAIL %s #%d: ctrl mismatch pc=%X/%X img=%d/%d depth=%u/%u\n",
                name, idx, a->pc, b->pc, a->image_id, b->image_id, a->host_depth, b->host_depth);
        return 0;
    }
    if (tid_a != tid_b || tid_a < 0) {
        fprintf(stderr, "FAIL %s #%d: logical trampoline ID mismatch %d vs %d\n", name, idx, tid_a, tid_b);
        return 0;
    }
    if (s_log_n[0] != s_log_n[1]) {
        fprintf(stderr, "FAIL %s #%d: callback count %d vs %d\n", name, idx, s_log_n[0], s_log_n[1]);
        return 0;
    }
    for (int i = 0; i < s_log_n[0]; ++i) {
        if (memcmp(&s_log[0][i], &s_log[1][i], sizeof(call_evt)) != 0) {
            fprintf(stderr, "FAIL %s #%d: callback[%d] mismatch kind=%u/%u tag=%u/%u\n",
                    name, idx, i, s_log[0][i].kind, s_log[1][i].kind, s_log[0][i].tag, s_log[1][i].tag);
            return 0;
        }
    }
    return 1;
}

static int run_pair(const char* name, int idx, spu_context* base,
                    void (*f_off)(spu_context*), void (*f_on)(spu_context*), int mutate) {
    static spu_context ca, cb;
    memcpy(&ca, base, sizeof(ca)); ca.ls = ca.ls_store;
    memcpy(&cb, base, sizeof(cb)); cb.ls = cb.ls_store;
    s_mutate_mode = mutate;

    s_cur_side = 0; s_log_n[0] = 0; g_spu_trampoline_fn = NULL;
    f_off(&ca);
    int tid_a = off_logical_tramp_id(g_spu_trampoline_fn);

    s_cur_side = 1; s_log_n[1] = 0; g_spu_trampoline_fn = NULL;
    f_on(&cb);
    int tid_b = on_logical_tramp_id(g_spu_trampoline_fn);

    return compare_ctx(name, idx, &ca, &cb, tid_a, tid_b);
}

int main(int argc, char** argv) {
    static spu_context base;
    const uint32_t corner_addrs[][3] = {
        { 0x00000u, 0x00100u, 0x00100u },
        { 0x3FFF0u, 0x3FFF0u, 0x7FFF0u },
        { 0x40000u, 0x00013u, 0x4001Fu },
        { 0xFFFFFu, 0x12345u, 0x52349u },
        { 0x3FFE0u, 0x3FFF1u, 0x3FFF2u },
        { 0x00007u, 0x00000u, 0x00010u },
    };
    for (int i = 0; i < 6; ++i) {
        init_random_ctx(&base, 1);
        static spu_context ca, cb;
        memcpy(&ca, &base, sizeof(ca)); ca.ls = ca.ls_store;
        memcpy(&cb, &base, sizeof(cb)); cb.ls = cb.ls_store;
        s_log_n[0] = s_log_n[1] = 0;
        off_ls_corner_cases(&ca, corner_addrs[i][0], corner_addrs[i][1], corner_addrs[i][2]);
        on_ls_corner_cases(&cb, corner_addrs[i][0], corner_addrs[i][1], corner_addrs[i][2]);
        if (!compare_ctx("ls_corners", i, &ca, &cb, 0, 0)) return 1;
    }
    printf("PASS ls_corners (6 edge-address & intra-LS alias cases)\n");

    for (int i = 0; i < 64; ++i) {
        init_random_ctx(&base, 1);
        if (!run_pair("w6_17C38", i, &base,
                      off_gt5p_b0173BF00_spu_func_00017C38,
                      on_gt5p_b0173BF00_spu_func_00017C38, i & 1)) return 1;

        init_random_ctx(&base, 1);
        base.gpr[3]._u32[0] = (xrand32() & 0x3F000u);
        uint32_t flg = (base.gpr[3]._u32[0] + 0x850u) & 0x3FFF0u;
        base.ls_store[flg + 3] = (uint8_t)(i & 1);
        if (!run_pair("w6_10BA8", i, &base,
                      off_gt5p_b0173BF00_spu_func_00010BA8,
                      on_gt5p_b0173BF00_spu_func_00010BA8, (i >> 1) & 1)) return 1;

        init_random_ctx(&base, 0);
        uint32_t dst = (i < 8) ? (0x3FF80u + (i * 3u)) : (xrand32() & 0x3FC00u);
        uint32_t src = (i & 1) ? (dst + ((i * 5u) & 0x3Fu)) : (xrand32() & 0x3FC00u);
        base.gpr[52]._u32[0] = dst;
        base.gpr[53]._u32[0] = src;
        base.gpr[55]._u32[0] = 0u;
        base.gpr[56]._u32[0] = 1u + (i & 3u);
        if (!run_pair("w6_23AB0", i, &base,
                      off_gt5p_b0173BF00_spu_func_00023AB0,
                      on_gt5p_b0173BF00_spu_func_00023AB0, 0)) return 1;

        init_random_ctx(&base, 1);
        base.gpr[3]._u32[0] = (xrand32() & 0x3D000u);
        if (!run_pair("w6_1E9E0", i, &base,
                      off_gt5p_b0173BF00_spu_func_0001E9E0,
                      on_gt5p_b0173BF00_spu_func_0001E9E0, i & 1)) return 1;
    }
    printf("PASS w6_prod_funcs (4 x 64 = 256 strict bit-exact states, logical trampoline IDs, 0 NaN diffs)\n");

#ifdef HAVE_REAL_8EE8
    int real_n = 0;
    for (int a = 1; a < argc; ++a) {
        FILE* f = fopen(argv[a], "rb");
        if (!f) continue;
        uint32_t pc = 0;
        memset(&base, 0, sizeof(base));
        base.ls = base.ls_store;
        base.image_id = 47;
        base.int_enable = 1;
        base.host_depth = 1;
        if (fread(&pc, 4, 1, f) == 1 &&
            fread(base.gpr, 1, sizeof(base.gpr), f) == sizeof(base.gpr) &&
            fread(base.ls_store, 1, SPU_LS_SIZE, f) == SPU_LS_SIZE) {
            base.pc = pc;
            if (!run_pair("real_8EE8", real_n, &base,
                          off_gt5p_b0196FF40_spu_func_00008EE8,
                          on_gt5p_b0196FF40_spu_func_00008EE8, 0)) {
                fclose(f);
                return 1;
            }
            real_n++;
        }
        fclose(f);
    }
    printf("PASS real_8EE8 (%d captured game states, bit-exact)\n", real_n);
#endif
    return 0;
}
"""

# Real SPU_LS_DIRECT=1 TU used by guard_test.exe: compiles with -DSPU_LS_DIRECT=1,
# uses real spu_ls_read128/spu_ls_write128, and registers via spu_register_function macro!
DIRECT_TU_C = r"""
#include "spu_context.h"
#include "spu_helpers.h"

extern void spu_begin_image(int image_id);
extern void spu_register_function(uint32_t addr, void (*fn)(spu_context*));
extern volatile int g_direct_tu_executed;

void real_direct_ls_entry(spu_context* ctx) {
    g_direct_tu_executed++;
    u128 v = spu_ls_read128(ctx, 0x200u);
    v._u32[0] ^= 0x12345678u;
    spu_ls_write128(ctx, 0x200u, v);
    ctx->gpr[3] = v;
    ctx->pc = 0u;
}

void real_direct_ls_irq(spu_context* ctx) {
    g_direct_tu_executed++;
    u128 v = spu_ls_read128(ctx, 0x210u);
    v._u32[0] ^= 0xCAFEBABEu;
    spu_ls_write128(ctx, 0x210u, v);
    ctx->pc = 0u;
}

void register_real_direct_tu(int image_id) {
    spu_begin_image(image_id);
    spu_register_function(0x4000u, real_direct_ls_entry);
    spu_register_function(0x0100u, real_direct_ls_irq);
}
"""

GUARD_TEST_C = r"""
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include "spu_context.h"
#include "ps3emu/geotrace.h"
#include "ps3emu/framerec.h"

extern void spu_begin_image(int image_id);
extern void spu_register_function(uint32_t addr, void (*fn)(spu_context*));
extern int  spu_run_with_halt(void (*entry)(spu_context*), spu_context* ctx);
extern void register_real_direct_tu(int image_id);
extern void real_direct_ls_entry(spu_context* ctx);
extern void real_direct_ls_irq(spu_context* ctx);

volatile int g_direct_tu_executed = 0;

/* Minimal non-SPU host stubs required by standalone spu_channels.c / spu_drain.c / spu_coherency.c */
uint8_t* vm_base = NULL;
uint8_t g_vm_page_bitmap[65536 / 8];
ps3_geotrace_fn volatile g_ps3_geotrace = NULL;
ps3_frec_fn volatile g_ps3_frec = NULL;
volatile signed char g_spurs_tid_wid[4096];
uint32_t g_ydkj_real_taskset_ea = 0;
uint32_t g_barrier_sync_watch = 0;
volatile unsigned g_wws_batch_gets = 0;
int g_cri_video_dma = 0;
uint32_t g_spu_image_src_ea = 0;
uint32_t g_spu_image_span = 0;
uint32_t g_spu_image_ls_start = 0;
int g_tl_on = 0;
volatile int g_yz_lockstep_on = 0;
volatile int g_spurs_pm_exited = 0;
volatile unsigned long long g_spurs_pm_polls = 0;
int pad_milestone_reached(const char* s) { (void)s; return 0; }
int gcm_frec_took_wake(void) { return 0; }
unsigned long long ps3_ms_now(void) { return 0; }
void spu_pm_flow_note_stop(spu_context* ctx, uint32_t code) { (void)ctx; (void)code; }
int cellSpurs_spu_policy_syscall(spu_context* ctx, uint32_t code) { (void)ctx; (void)code; return 0; }
void spu_spurs_job_exit(spu_context* ctx) { (void)ctx; }
void spu_spurs_on_halt(spu_context* ctx) { (void)ctx; }
int spu_spurs_handle_stop(spu_context* ctx, uint32_t code) { (void)ctx; (void)code; return 0; }
void cellGcm_spu_put_notify(uint32_t ea, uint32_t size) { (void)ea; (void)size; }
int cellSpurs_spu_event_flag_set(uint32_t ea, uint16_t bits) { (void)ea; (void)bits; return 0; }
void ps3_tl(int k, uint32_t a, uint32_t b) { (void)k; (void)a; (void)b; }
void ps3_tl_rec(int k, uint32_t a, uint32_t b, uint32_t c) { (void)k; (void)a; (void)b; (void)c; }
void yz_lockstep_register(const char* n) { (void)n; }
void yz_lockstep_tick(spu_context* ctx) { (void)ctx; }
void yz_lockstep_unregister(void) {}
void yz_lockstep_block_begin(void) {}
void yz_lockstep_block_end(void) {}
void spu_interp_run(spu_context* ctx, uint32_t max_steps) { (void)ctx; (void)max_steps; }
void spu_interp_run_until(spu_context* ctx, uint32_t stop_pc, uint32_t max_steps) { (void)ctx; (void)stop_pc; (void)max_steps; }
int spurs_ef_set_from_spu(uint32_t ea, uint16_t bits) { (void)ea; (void)bits; return 0; }
int spu_taskset_consume_wake(spu_context* ctx) { (void)ctx; return 0; }
void spu_taskset_parked_add(spu_context* ctx) { (void)ctx; }
void spu_taskset_wait_signal(spu_context* ctx, uint32_t ms) { (void)ctx; (void)ms; }
void spu_taskset_parked_del(spu_context* ctx) { (void)ctx; }
uint16_t spu_ef_bits_take(uint32_t ea) { (void)ea; return 0; }
int gcm_frec_check_park(uint32_t ea, uint32_t size) { (void)ea; (void)size; return 0; }
void spurs_ready_line_written(uint32_t ea, uint32_t sz) { (void)ea; (void)sz; }
void gcm_note_spu_put(uint32_t ea, uint32_t sz) { (void)ea; (void)sz; }

static void ptr_fn(spu_context* ctx) {
    u128 v = spu_ls_read128(ctx, 0x100u);
    v._u32[0] ^= 0x55AA55AAu;
    spu_ls_write128(ctx, 0x100u, v);
    ctx->pc = 0x4100u;
}

static void ptr_queues_direct_for_drain(spu_context* ctx) {
    /* Pointer-backed caller (img 52) queues real direct-LS target (img 51) onto trampoline */
    ctx->pc = 0x4000u;
    g_spu_trampoline_fn = real_direct_ls_entry;
}

static void ptr_noop(spu_context* ctx) {
    ctx->pc = 0x4100u;
}

int main(int argc, char** argv) {
    const char* mode = (argc > 1) ? argv[1] : "eligible";

    /* Image 51: REAL SPU_LS_DIRECT=1 TU; Image 52: pointer-backed (e.g. RAW SPU) */
    register_real_direct_tu(51);
    spu_begin_image(52);
    spu_register_function(0x4000u, ptr_fn);
    spu_register_function(0x4040u, ptr_queues_direct_for_drain);
    spu_register_function(0x4080u, ptr_noop);

    static spu_context ctx;
    static uint8_t alt_ls[SPU_LS_SIZE];
    spu_context_init(&ctx, 0u);
    memset(alt_ls, 0, sizeof(alt_ls));

    if (strcmp(mode, "eligible") == 0) {
        /* 1. Default ls == ls_store: real direct-LS TU runs and modifies ls_store[0x200] */
        ctx.image_id = 51; ctx.pc = 0x4000u;
        ctx.ls_store[0x200] = 0x10; ctx.ls_store[0x201] = 0x20;
        ctx.ls_store[0x202] = 0x30; ctx.ls_store[0x203] = 0x40;
        if (!spu_direct_ls_eligible(&ctx, real_direct_ls_entry)) return 1;
        spu_run_with_halt(real_direct_ls_entry, &ctx);
        if (g_direct_tu_executed != 1 || ctx.ls_store[0x200] != (0x10 ^ 0x12)) return 1;

        /* 2. Alternate ls != ls_store: pointer-backed img 52 STILL runs and writes alt_ls */
        ctx.ls = alt_ls;
        ctx.image_id = 52; ctx.pc = 0x4000u;
        alt_ls[0x100] = 0x11; alt_ls[0x101] = 0x22; alt_ls[0x102] = 0x33; alt_ls[0x103] = 0x44;
        if (!spu_direct_ls_eligible(&ctx, ptr_fn)) return 1;
        spu_run_with_halt(ptr_fn, &ctx);
        if (alt_ls[0x100] != (0x11 ^ 0x55) || alt_ls[0x101] != (0x22 ^ 0xAA)) return 1;

        /* 3. Alternate ls != ls_store: direct-LS img 51 reported INELIGIBLE */
        ctx.image_id = 51;
        if (spu_direct_ls_eligible(&ctx, real_direct_ls_entry)) return 1;
        printf("PASS dispatch_guard_eligibility (real SPU_LS_DIRECT=1 TU + pointer-backed coexistence)\n");
        return 0;
    }

    ctx.ls = alt_ls;
    g_direct_tu_executed = 0;

    if (strcmp(mode, "abort_rwh") == 0) {
        ctx.image_id = 51; ctx.pc = 0x4000u;
        spu_run_with_halt(real_direct_ls_entry, &ctx);
    } else if (strcmp(mode, "abort_ib") == 0) {
        ctx.image_id = 51; ctx.pc = 0x4000u;
        spu_indirect_branch(&ctx);
    } else if (strcmp(mode, "abort_nested_drain") == 0) {
        /* Pointer-backed caller (img 52) queues direct-LS target (img 51) through spu_drain_call */
        ctx.image_id = 52; ctx.host_depth = 1; ctx.pc = 0x4040u;
        ptr_queues_direct_for_drain(&ctx);
        spu_drain_call(&ctx, 0x4100u);
    } else if (strcmp(mode, "abort_inline_drain") == 0) {
        /* Pointer-backed caller (img 52) queues direct-LS target (img 51) through SPU_DRAIN macro */
        ctx.image_id = 52; ctx.host_depth = 0; ctx.pc = 0x4040u;
        ptr_queues_direct_for_drain(&ctx);
        SPU_DRAIN(&ctx);
    } else if (strcmp(mode, "abort_irq_drain") == 0) {
        /* Pending IRQ on alternate LS: LS[0] = SPU `bra 0x00100` (0x30002000 BE) so
         * spu_take_interrupt actually takes the interrupt and resolves vector 0x100
         * to direct-LS image 51 -> spu_drain_call_irq aborts BEFORE vf(ctx) runs! */
        alt_ls[0] = 0x30; alt_ls[1] = 0x00; alt_ls[2] = 0x20; alt_ls[3] = 0x00;
        ctx.image_id = 51; ctx.host_depth = 1; ctx.pc = 0x4080u;
        ctx.int_enable = 1; ctx.event_status = 0x20u; ctx.event_mask = 0x20u;
        g_spu_trampoline_fn = ptr_noop;
        spu_drain_call(&ctx, 0x4100u);
    } else {
        return 2;
    }
    fprintf(stderr, "ERROR: expected abort did not occur (executed=%d)\n", g_direct_tu_executed);
    return 0;
}
"""

PROBE_TEST_C = r"""
#include <stdio.h>
#include <string.h>
#include "spu_context.h"

int g_spu_ls_watch_n = 1;
static const uint8_t* s_watch_ptr = NULL;
static uint32_t s_watch_lsa = 0;
static int s_watch_wr = -1;

void spu_ls_watch_slow(uint32_t lsa, int is_write, const uint8_t* p, uint32_t pc, uint32_t lr) {
    (void)pc; (void)lr;
    s_watch_lsa = lsa; s_watch_wr = is_write; s_watch_ptr = p;
}

int main(void) {
    static spu_context ctx;
    spu_context_init(&ctx, 0u);
    u128 v;
    v._u32[0] = 0x11223344u; v._u32[1] = 0x55667788u;
    v._u32[2] = 0x99AABBCCu; v._u32[3] = 0xDDEEFF00u;
    spu_ls_write128(&ctx, 0x3FFF0u, v);
    if (s_watch_lsa != 0x3FFF0u || s_watch_wr != 1 || s_watch_ptr != &ctx.ls_store[0x3FFF0u]) {
        fprintf(stderr, "FAIL probe write watch\n"); return 1;
    }
    u128 r = spu_ls_read128(&ctx, 0x3FFF0u);
    if (s_watch_lsa != 0x3FFF0u || s_watch_wr != 0 || s_watch_ptr != &ctx.ls_store[0x3FFF0u] ||
        memcmp(&r, &v, 16) != 0) {
        fprintf(stderr, "FAIL probe read watch\n"); return 1;
    }
    printf("PASS probe_enabled_direct_ls\n");
    return 0;
}
"""

MACRO_CONFLICT_C = r"""
#define spu_register_function gt5p_audio_register_function
#include "spu_context.h"
int dummy(void) { return 0; }
"""


def main() -> int:
    w6_src = (ROOT / "generated/spu_lifted/b0173BF00/spu_recomp.c").read_text(encoding="utf-8", errors="replace")
    bodies = [extract_fn(w6_src, fn) for fn in W6_FUNCS]

    state_files = sorted((ROOT / "scratch/pv/blendstates/v0").glob("state-*.bin"))[:20]
    real_8ee8_body = None
    if state_files:
        w4_p = ROOT / "generated/spu_lifted/b0196FF40/spu_recomp.c"
        if w4_p.exists():
            real_8ee8_body = extract_fn(w4_p.read_text(encoding="utf-8", errors="replace"),
                                        "gt5p_b0196FF40_spu_func_00008EE8")

    defined = set(W6_FUNCS)
    if real_8ee8_body:
        defined.add("gt5p_b0196FF40_spu_func_00008EE8")
    all_bodies = bodies + ([real_8ee8_body] if real_8ee8_body else [])
    extra_callees = find_external_callees(all_bodies, defined)

    tmp = Path(tempfile.mkdtemp(prefix="spu_ls_direct_test_"))
    try:
        (tmp / "tu_off.c").write_text(make_tu_source("off", bodies, extra_callees, real_8ee8_body), encoding="utf-8")
        (tmp / "tu_on.c").write_text(make_tu_source("on", bodies, extra_callees, real_8ee8_body), encoding="utf-8")
        (tmp / "harness.c").write_text(HARNESS_C, encoding="utf-8")
        (tmp / "direct_tu.c").write_text(DIRECT_TU_C, encoding="utf-8")
        (tmp / "guard_test.c").write_text(GUARD_TEST_C, encoding="utf-8")
        (tmp / "probe_test.c").write_text(PROBE_TEST_C, encoding="utf-8")
        (tmp / "macro_conflict.c").write_text(MACRO_CONFLICT_C, encoding="utf-8")

        inc_flags = [f"-I{SPU_DIR}", f"-I{INC_DIR}"]
        extra_def = ["-DHAVE_REAL_8EE8"] if real_8ee8_body else []

        # 1. Compile OFF and ON TUs with exact production flags
        for tag, val in [("off", "0"), ("on", "1")]:
            cmd = [CLANG, "/c", *PROD_CFLAGS, f"-DSPU_LS_DIRECT={val}", *inc_flags,
                   f"/Fo{tmp/f'tu_{tag}.obj'}", str(tmp / f"tu_{tag}.c")]
            r = subprocess.run(cmd, capture_output=True, text=True)
            if r.returncode != 0:
                print(f"COMPILE tu_{tag} FAILED:\n{r.stderr}", file=sys.stderr)
                return 1

        # 2. Stage A Assembly Gate (heuristic static regex estimates)
        dis_off = parse_objdump_fns(subprocess.run([OBJDUMP, "-d", str(tmp / "tu_off.obj")],
                                                   check=True, capture_output=True, text=True).stdout)
        dis_on = parse_objdump_fns(subprocess.run([OBJDUMP, "-d", str(tmp / "tu_on.obj")],
                                                  check=True, capture_output=True, text=True).stdout)
        print("=== Stage A Assembly Gate (heuristic static regex estimates; body rsp trims 25 insns) ===")
        print(f"{'Fn':10s} {'Mode':6s} {'Insns':>6s} {'Frame':>6s} {'ls_ptr':>6s} {'ctx_ld':>6s} {'ctx_st':>6s} {'xmm_sv':>6s} {'rsp_ld':>6s} {'rsp_st':>6s} {'jcc':>5s}")
        for fn in W6_FUNCS:
            short = fn.split("_")[-1]
            s0 = asm_stats(dis_off[f"off_{fn}"])
            s1 = asm_stats(dis_on[f"on_{fn}"])
            for mtag, st in [("OFF", s0), ("ON", s1)]:
                print(f"{short:10s} {mtag:6s} {st['insns']:6d} {st['frame']:6d} {st['ls_ptr']:6d} "
                      f"{st['ctx_ld']:6d} {st['ctx_st']:6d} {st['xmm_sv']:6d} "
                      f"{st['body_rsp_ld']:6d} {st['body_rsp_st']:6d} {st['jcc']:5d}")
            assert s1["ls_ptr"] == 0, f"{short}: expected 0 ls_ptr reloads, got {s1['ls_ptr']}"
            assert s1["ctx_ld"] < s0["ctx_ld"], f"{short}: expected ctx_ld reduction ({s0['ctx_ld']} -> {s1['ctx_ld']})"
            assert s1["jcc"] == s0["jcc"], f"{short}: unexpected branch delta ({s0['jcc']} -> {s1['jcc']})"
        print("PASS Stage A assembly gate")

        # 3. Stage B Strict Bit-Exact Differential Parity
        exe = tmp / "parity.exe"
        cmd = [CLANG, *PROD_CFLAGS, *extra_def, *inc_flags,
               str(tmp / "harness.c"), str(tmp / "tu_off.obj"), str(tmp / "tu_on.obj"),
               f"/Fe{exe}"]
        r = subprocess.run(cmd, capture_output=True, text=True)
        if r.returncode != 0:
            print(f"LINK parity.exe FAILED:\n{r.stderr}", file=sys.stderr)
            return 1
        r = subprocess.run([str(exe), *(str(p) for p in state_files)], capture_output=True, text=True)
        print(r.stdout.strip())
        if r.returncode != 0:
            print(f"PARITY FAILED:\n{r.stderr}", file=sys.stderr)
            return 1

        # 4. Probe-enabled compile + watch-hook check under SPU_LS_DIRECT=1
        probe_exe = tmp / "probe_test.exe"
        probe_flags = [f for f in PROD_CFLAGS if f != "-DSPU_LS_NO_PROBES"]
        r = subprocess.run([CLANG, *probe_flags, "-DSPU_LS_DIRECT=1", *inc_flags,
                            str(tmp / "probe_test.c"), f"/Fe{probe_exe}"], capture_output=True, text=True)
        if r.returncode != 0:
            print(f"PROBE COMPILE FAILED:\n{r.stderr}", file=sys.stderr)
            return 1
        r = subprocess.run([str(probe_exe)], capture_output=True, text=True)
        print(r.stdout.strip())
        if r.returncode != 0:
            print(f"PROBE TEST FAILED:\n{r.stderr}", file=sys.stderr)
            return 1

        # 5. Negative compile test: FMA wrapper macro conflict must fail loudly at compile time
        r_neg = subprocess.run([
            CLANG, "/c", *PROD_CFLAGS, "-DSPU_LS_DIRECT=1", *inc_flags,
            f"/Fo{tmp/'macro_conflict.obj'}", str(tmp / "macro_conflict.c"),
        ], capture_output=True, text=True)
        if r_neg.returncode == 0 or "cannot be combined with a custom spu_register_function wrapper" not in r_neg.stderr:
            print(f"MACRO CONFLICT GUARD FAILED: rc={r_neg.returncode} stderr={r_neg.stderr[:400]}", file=sys.stderr)
            return 1
        print("PASS fma_macro_conflict_guard (#error blocks SPU_LS_DIRECT=1 with custom spu_register_function)")

        # 6. Release-enforced dispatch guard across ALL 5 entry/re-entry/drain/IRQ paths with REAL SPU_LS_DIRECT=1 TU
        direct_obj = tmp / "direct_tu.obj"
        r = subprocess.run([
            CLANG, "/c", *PROD_CFLAGS, "-DSPU_LS_DIRECT=1", *inc_flags,
            f"/Fo{direct_obj}", str(tmp / "direct_tu.c"),
        ], capture_output=True, text=True)
        if r.returncode != 0:
            print(f"COMPILE direct_tu.c FAILED:\n{r.stderr}", file=sys.stderr)
            return 1

        ch_obj = tmp / "spu_channels.obj"
        r = subprocess.run([
            CLANG, "/c", "/DWIN32", "/D_WINDOWS", "/O2", "/Ob2", "/DNDEBUG", "/std:c17", "-MD",
            "/W3", "/utf-8", "/wd4244", "/wd4267", "/wd4146", "/wd4305", "/wd4018", "-msse4.1",
            "-D_CRT_SECURE_NO_WARNINGS",
            f"-I{SPU_DIR}", f"-I{INC_DIR}",
            f"-I{SPU_DIR.parent / 'ppu'}", f"-I{SPU_DIR.parent / 'memory'}", f"-I{SPU_DIR.parent / 'syscalls'}",
            f"/Fo{ch_obj}", str(SPU_DIR / "spu_channels.c"),
        ], capture_output=True, text=True)
        if r.returncode != 0:
            print(f"COMPILE real spu_channels.c FAILED:\n{r.stderr[:1200]}", file=sys.stderr)
            return 1

        guard_exe = tmp / "guard_test.exe"
        r = subprocess.run([
            CLANG, "/DWIN32", "/D_WINDOWS", "/O2", "/Ob2", "/DNDEBUG", "/std:c17", "-MD",
            "/utf-8", "-msse4.1", "-D_CRT_SECURE_NO_WARNINGS", *inc_flags,
            f"-I{SPU_DIR.parent / 'ppu'}", f"-I{SPU_DIR.parent / 'memory'}", f"-I{SPU_DIR.parent / 'syscalls'}",
            str(tmp / "guard_test.c"), str(direct_obj), str(ch_obj),
            str(SPU_DIR / "spu_coherency.c"), str(SPU_DIR / "spu_drain.c"),
            f"/Fe{guard_exe}",
        ], capture_output=True, text=True)
        if r.returncode != 0:
            print(f"LINK guard_test.exe FAILED:\n{r.stderr[:1200]}", file=sys.stderr)
            return 1

        r_ok = subprocess.run([str(guard_exe), "eligible"], capture_output=True, text=True)
        print(r_ok.stdout.strip())
        if r_ok.returncode != 0:
            print(f"GUARD ELIGIBLE FAILED:\n{r_ok.stderr}", file=sys.stderr)
            return 1

        abort_cases = [
            ("abort_rwh", "spu_run_with_halt"),
            ("abort_ib", "spu_indirect_branch"),
            ("abort_nested_drain", "spu_drain_call"),
            ("abort_inline_drain", "spu_drain"),
            ("abort_irq_drain", "spu_drain_call_irq"),
        ]
        for mode_arg, expected_where in abort_cases:
            r_ab = subprocess.run([str(guard_exe), mode_arg], capture_output=True, text=True)
            if r_ab.returncode == 0 or "FATAL: SPU_LS_DIRECT" not in r_ab.stderr or expected_where not in r_ab.stderr:
                print(f"GUARD {mode_arg} FAILED: rc={r_ab.returncode} stderr={r_ab.stderr!r}", file=sys.stderr)
                return 1
        print(f"PASS release-enforced dispatch guard ({len(abort_cases)}/5 paths reject before direct code executes: "
              + ", ".join(w for _, w in abort_cases) + ")")

        print("ALL SPU_LS_DIRECT STAGE A + STAGE B TESTS PASS")
        return 0
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    raise SystemExit(main())
