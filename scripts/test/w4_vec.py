"""Check the W4 vertex/packing helper copies (scripts/diag/w4_vec.py).

python scripts/test/w4_vec.py <spu_recomp.c> <runtime root> <capture dir> [--vectors N]

1. Each AVX2 helper against the spu_helpers.h version it replaces, in the
   same build (no FMA, SSE4.1), bit for bit, except that a result from two
   or more NaN operands need only be NaN (which payload survives follows
   clang's operand order at each use, also in the original): random bit
   patterns, then special values
   (zeros, denormals, infinities, NaNs of both signs, values at and around
   2^31 and 2^32), every shift count.
2. Every lifted function in LS 0xB800-0xD400, original and patched, run
   from each private SPUCAP1 state whose address is one of them, under a
   copy of the runtime's dispatch loop (SPU_DRAIN: spu_tlc, interrupt check
   per hop, spu_indirect_branch lookup) until the first transfer outside the
   range. Registers, local store, pc, steps, the recent-pc ring, the pending
   transfer and the exit must match. Repeated with an interrupt pending,
   with GT5P_W4_VEC=0, and timed (TSC, median of 31, alternating order).
   The native hooks inside the range (C440 packer, skinning) are stubbed
   declining, as they are unarmed or decline in both builds.
"""
import argparse
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "diag"))
from cwake_build import CLANG, env_vc
import w4_vec as gen

UNIT = r"""
#include <stdio.h>
static uint64_t rng = 0x9E3779B97F4A7C15ull;
static uint32_t next(void) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return (uint32_t)rng; }
static const uint32_t special[] = {0, 0x80000000u, 1, 0x80000001u, 0x007FFFFFu, 0x807FFFFFu, 0x00800000u,
    0x3F800000u, 0xBF800000u, 0x7F7FFFFFu, 0xFF7FFFFFu, 0x7F800000u, 0xFF800000u, 0x7FC00000u, 0xFFC00000u,
    0x7F800001u, 0xFFBFFFFFu, 0x4F000000u, 0x4EFFFFFFu, 0x4F800000u, 0x4F7FFFFFu, 0x3EFFFFFFu, 0x3F7FFFFFu,
    0x5F800000u, 0x33800000u, 0xB3800000u, 0x3F000000u, 0x34000000u};
static uint32_t pick(int k) {
    switch (next() & 3) {
    case 0: return special[next() % (sizeof special / 4)];
    case 1: return special[next() % (sizeof special / 4)] ^ (next() & 3);
    case 2: { uint32_t e = 100 + next() % 60; return (next() & 0x807FFFFFu) | (e << 23); }
    default: return next();
    }
}
static u128 vec(int k) { u128 r; for (int i = 0; i < 4; i++) r._u32[i] = k ? pick(k) : next(); return r; }
#define ISNAN(x) (((x) & 0x7FFFFFFFu) > 0x7F800000u)
static int same16(const char* op, u128 a, u128 b, u128 c, u128 r, u128 s) {
    if (!memcmp(&r, &s, 16)) return 1;
    int bad = 0;
    for (int i = 0; i < 4; i++) {
        /* With two NaN operands clang's operand order at each use decides
         * which payload survives; it differs between builds of the original
         * too. Only NaN-ness is required there. */
        const int nans = ISNAN(a._u32[i]) + ISNAN(b._u32[i]) + ISNAN(c._u32[i]);
        if (r._u32[i] == s._u32[i] || (nans >= 2 && ISNAN(r._u32[i]) && ISNAN(s._u32[i]))) continue;
        bad = 1;
        fprintf(stderr, "%s a=%08X b=%08X c=%08X original=%08X avx2=%08X\n", op, a._u32[i], b._u32[i],
                    c._u32[i], r._u32[i], s._u32[i]);
    }
    return !bad;
}
#define SAME(x, y) same16(#y, a, b, c, x, y)
#define EXACT(x, y) (memcmp(&(x), &(y), 16) == 0)
__attribute__((target("avx2,no-fma"), noinline)) static int unit(long n) {
    for (long j = 0; j < n; j++) {
        const int k = (int)(j & 1);
        u128 a = vec(k), b = vec(k), c = vec(k), r, s;
        r = spu_fma(a, b, c); s = w4v_fma(a, b, c); if (!SAME(r, s)) return 10;
        r = spu_fms(a, b, c); s = w4v_fms(a, b, c); if (!SAME(r, s)) return 11;
        r = spu_fnms(a, b, c); s = w4v_fnms(a, b, c); if (!SAME(r, s)) return 12;
        b._u32[0] = next() & (j & 2 ? 0x3F : 0xFFFFFFFFu);
        r = spu_shlqby(a, b); s = w4v_shlqby(a, b); if (!EXACT(r, s)) return 15;
        r = spu_rotqmby(a, b); s = w4v_rotqmby(a, b); if (!EXACT(r, s)) return 16;
    }
    for (uint32_t sh = 0; sh < 64; sh++) {
        u128 a = vec(0), b = vec(0), c = b, r, s;
        b._u32[0] = sh; r = spu_shlqby(a, b); s = w4v_shlqby(a, b); if (!EXACT(r, s)) return 17;
        b._u32[0] = 0u - sh; r = spu_rotqmby(a, b); s = w4v_rotqmby(a, b); if (!EXACT(r, s)) return 18;
    }
    return 0;
}
"""

DRIVER = r"""
#include <stdio.h>
#include <stdlib.h>
SPU_THREAD_LOCAL void (*g_spu_trampoline_fn)(spu_context*);
SPU_THREAD_LOCAL uint32_t g_spu_recent[256];
SPU_THREAD_LOCAL uint32_t g_spu_recent_n;
volatile int g_spu_fast = 1, g_yz_lockstep_on = 0, g_spu_tlc_fast = 1, g_spu_chain_back = 1;
unsigned g_spu_stack_reset_n = 0;
volatile unsigned g_spu_gate = 1; /* the separate tests run */
void* volatile g_pm_flow_ctx = 0;
volatile int g_spu_task_any = 0;
int g_spu_ib_direct = 0;
int spu_ib_direct_init(void) { return 0; }
void spu_indirect_branch(spu_context* ctx) { (void)ctx; abort(); }
int gt5p_cull_c440(spu_context* c, int f) { (void)c; (void)f; return 0; }
int gt5p_skin_c740(spu_context* c, int f) { (void)c; (void)f; return 0; }
int gt5p_skin_c760(spu_context* c, int f) { (void)c; (void)f; return 0; }
int gt5p_skin_blk(spu_context* c, int f) { (void)c; (void)f; return 0; }
int gt5p_skin_post(spu_context* c, int f) { (void)c; (void)f; return 0; }
void gt5p_skin_end(spu_context* c) { (void)c; }
static void drain(spu_context* c, kernel (*look)(uint32_t)) {
    while (g_spu_trampoline_fn && !g_exit) {
        kernel tf = g_spu_trampoline_fn;
        g_spu_trampoline_fn = 0;
        g_spu_recent[g_spu_recent_n++ & 255] = (uint32_t)(c->pc & SPU_LS_MASK);
        c->steps++;
        if (c->int_enable && (c->event_status & c->event_mask)) { g_spu_trampoline_fn = tf; g_exit = 0xEEEEEEEEu; return; }
        if (tf == spu_indirect_branch) {
            const uint32_t pc = (uint32_t)c->pc & SPU_LS_MASK & ~3u;
            kernel f = look(pc);
            if (!f) { g_spu_trampoline_fn = tf; g_exit = 0x80000000u | pc; return; }
            tf = f;
        }
        tf(c);
    }
}
static spu_context a, b;
static unsigned char ls[2][262144], state[2048+262144];
static void reset(spu_context* c, int i, int irq) {
    memset(c, 0, sizeof *c);
    c->ls = ls[i];
    memcpy(c->gpr, state, 2048);
    memcpy(c->ls, state+2048, 262144);
    if (irq) { c->int_enable = 1; c->event_status = c->event_mask = 2; }
    g_spu_recent_n = 0; memset(g_spu_recent, 0, sizeof g_spu_recent);
    g_spu_trampoline_fn = 0; g_exit = 0;
}
typedef struct { uint32_t exit, n, ring[256]; int pending; } after;
static unsigned long long run(kernel fn, kernel (*look)(uint32_t), spu_context* c, int i, int irq, after* o) {
    reset(c, i, irq);
    _mm_lfence();
    unsigned long long t = __rdtsc();
    _mm_lfence();
    fn(c);
    drain(c, look);
    _mm_lfence();
    t = __rdtsc() - t;
    o->exit = g_exit; o->n = g_spu_recent_n; o->pending = g_spu_trampoline_fn != 0;
    memcpy(o->ring, g_spu_recent, sizeof o->ring);
    return t;
}
static int same(after* x, after* y) {
    return !memcmp(a.gpr, b.gpr, 2048) && !memcmp(a.ls, b.ls, 262144) && a.pc == b.pc && a.steps == b.steps &&
           x->exit == y->exit && x->n == y->n && !memcmp(x->ring, y->ring, sizeof x->ring) && x->pending == y->pending;
}
static int cmp(const void* p, const void* q) {
    unsigned long long x = *(const unsigned long long*)p, y = *(const unsigned long long*)q;
    return (x > y) - (x < y);
}
int main(int argc, char** argv) {
    if (!w4v_supported()) return 2;
    if (argc > 1 && !strcmp(argv[1], "--unit")) return unit(atol(argv[2]));
    for (int n = 1; n < argc; n++) {
        FILE* f = fopen(argv[n], "rb");
        char magic[8]; unsigned h[4];
        if (!f || fread(magic, 1, 8, f) != 8 || memcmp(magic, "SPUCAP1", 8) || fread(h, 4, 4, f) != 4 ||
            fread(state, 1, sizeof state, f) != sizeof state || fgetc(f) != EOF) return 3;
        fclose(f);
        kernel ref = ref_look(h[0]), vec = vec_look(h[0]);
        if (!ref || !vec) return 4;
        for (int mode = 0; mode < 3; mode++) {       /* timed, interrupt pending, switch off */
            const int reps = mode ? 1 : 31;
            _putenv(mode == 2 ? "GT5P_W4_VEC=0" : "GT5P_W4_VEC=1");
            w4v_mode = 0;
            unsigned long long x[31], y[31];
            after ox, oy;
            for (int j = 0; j < reps; ++j) {
                if (j & 1) { y[j] = run(vec, vec_look, &b, 1, mode == 1, &oy); x[j] = run(ref, ref_look, &a, 0, mode == 1, &ox); }
                else { x[j] = run(ref, ref_look, &a, 0, mode == 1, &ox); y[j] = run(vec, vec_look, &b, 1, mode == 1, &oy); }
                if (!same(&ox, &oy)) {
                    fprintf(stderr, "mismatch %s mode %d exit %08X/%08X steps %u/%u\n", argv[n], mode,
                            ox.exit, oy.exit, a.steps, b.steps);
                    return 5;
                }
            }
            if (!mode) {
                qsort(x, reps, sizeof *x, cmp); qsort(y, reps, sizeof *y, cmp);
                printf("%04X %llu %llu %u %08X", h[0], x[15], y[15], a.steps, ox.exit);
                for (unsigned k = 0; k < ox.n && k < 256; ++k) printf(" %X", ox.ring[k]);
                printf("\n");
            }
        }
    }
    return 0;
}
"""


def build(source):
    fns = gen.functions(source)
    rng = [pc for pc in fns if gen.LO <= int(pc, 16) < gen.HI]
    # The regpromo copies are not built here; GT5P_RP_MODE() is 0 (their default).
    keep = lambda text: "\n".join(l for l in text.split("\n") if "/* spu_regpromo */" not in l)
    mini = "\n\n".join(keep(source[fns[pc][0]:fns[pc][1]]) for pc in rng)
    patched, names = gen.patch(mini)
    called = set(re.findall(gen.FN + r"([0-9A-F]{4,5})", mini))
    outside = sorted(called - set(rng))
    pat = gen.FN + r"([0-9A-F]{4,5})"
    ref = re.sub(pat, r"ref_\1", mini).replace("\nvoid ref_", "\nstatic void ref_")
    ref = re.sub(r"^void ref_", "static void ref_", ref)
    look = lambda prefix, nm: (f"static kernel {nm}(uint32_t pc) {{ switch (pc) {{"
                               + "".join(f" case 0x{pc}: return {prefix}{pc};" for pc in rng)
                               + " default: return 0; } }")
    head = ['#include "spu_recomp.h"', '#include "spu_helpers.h"', "#include <string.h>",
            "#define GT5P_HOOK_FUSED 0", "static uint32_t g_exit;", "typedef void (*kernel)(spu_context*);",
            "int gt5p_cull_c440(spu_context*, int); int gt5p_skin_c740(spu_context*, int);",
            "int gt5p_skin_c760(spu_context*, int); int gt5p_skin_blk(spu_context*, int);",
            "int gt5p_skin_post(spu_context*, int); void gt5p_skin_end(spu_context*);"]
    head += [f"static void ref_{pc}(spu_context* c);" for pc in rng]
    head += [f"static void ref_{pc}(spu_context* c) {{ (void)c; g_exit = 0x{pc}u; }}\n"
             f"void {gen.FN}{pc}(spu_context* c) {{ (void)c; g_exit = 0x{pc}u; }}" for pc in outside]
    return "\n".join(head + [ref, patched, look("ref_", "ref_look"), look(gen.FN, "vec_look"), UNIT, DRIVER]), names


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    for name in ("lift", "runtime", "captures"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--vectors", type=int, default=2000000)
    args = parser.parse_args()
    source = args.lift.read_text(encoding="utf-8")
    patched, _ = gen.patch(source)
    try:
        gen.patch(patched)
        raise AssertionError("patched twice")
    except ValueError:
        pass
    if patched.count("/* w4_vec */") != len(gen.selected(source)) or "gt5p_cull_c440(ctx" not in patched:
        raise AssertionError("hook selection")
    text, names = build(source)
    inputs = [f for pc in gen.functions(source) if gen.LO <= int(pc, 16) < gen.HI
              for f in sorted(args.captures.resolve().glob(pc + "-*.bin"))]
    with tempfile.TemporaryDirectory() as td:
        src = Path(td) / "bench.c"
        src.write_text(text)
        rt = args.runtime.resolve()
        # The lifted image's flags in the game build (without its profile).
        subprocess.run([CLANG, "/nologo", "/O2", "/Ob2", "/DNDEBUG", "/std:c17", "-msse4.1",
                        "/DSPU_CODEGEN_HELPERS", "/DSPU_LS_NO_PROBES",
                        "/D_CRT_SECURE_NO_WARNINGS", "/I" + str(args.lift.parent), "/I" + str(rt / "runtime/spu"),
                        "/I" + str(rt / "include"), str(src)],
                       env=dict(os.environ, **env_vc()), cwd=td, check=True)
        exe = Path(td) / "bench.exe"
        status = subprocess.run([exe, "--unit", str(args.vectors)], timeout=600).returncode
        if status:
            sys.exit(f"helper check failed with status {status}")
        print(f"helpers: {args.vectors} random/special vector sets and all shift counts exact")
        rows = ""
        for start in range(0, len(inputs), 64):
            result = subprocess.run([exe, *map(str, inputs[start:start + 64])], text=True,
                                    stdout=subprocess.PIPE, timeout=300)
            if result.returncode:
                sys.exit(f"function check failed with status {result.returncode} at batch {start}")
            rows += result.stdout
    by = {}
    for row in rows.splitlines():
        pc, x, y, n, ex, *ring = row.split()
        e = by.setdefault(pc, [0, 0, 0, 0, set(), {}])
        e[0] += 1; e[1] += int(x); e[2] += int(y); e[3] += int(n)
        e[4] |= set(ring); e[5][ex] = e[5].get(ex, 0) + 1
    print(f"{len(names)} copies: {' '.join(names)}")
    for pc, (k, x, y, n, ring, exits) in by.items():
        print(f"{pc}: {k} states exact (also interrupt pending, switch off); {n / k:.1f} hops; exits {exits}")
        print(f"  reached by hop: {' '.join(sorted(ring))}")
        print(f"  summed median TSC {x} -> {y} ({x / y:.2f}x)")


if __name__ == "__main__":
    main()
