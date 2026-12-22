"""Compare a W4 region function with the lifted functions it replaces.

python scripts/test/w4_region.py <spu_recomp.c> <runtime root> <capture dir> [--region pack]

Each private SPUCAP1 state whose address is a region member is run twice
from the member's entry: once through the lifted functions under a copy of
the runtime's dispatch loop (SPU_DRAIN with spu_tlc, an interrupt check per
hop and spu_indirect_branch lookup), and once through the patched entry
(GT5P_W4_REGION=1) under the same loop. Both stop at the first transfer to
a function outside the region, or where the runtime would take an
interrupt. All registers, local store, pc, step count, the recent-pc ring,
the pending transfer and the exit target must be identical. Every state
also runs with an interrupt pending at entry, with the region switch off
and with the code slot not covering the region. Timings include entry and
exit (the register load and write-back).
"""
import argparse
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "diag"))
from cwake_build import CLANG, env_vc
import w4_region as gen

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
int spu_tailret_enabled(void) { return 0; }
void spu_indirect_branch(spu_context* ctx) { (void)ctx; abort(); }
static uint32_t g_exit;
typedef void (*kernel)(spu_context*);
/* SPU_DRAIN, spu_tlc's fast path and spu_indirect_branch's lookup; stops
 * outside the region or where spu_take_interrupt would run. */
static void drain(spu_context* c, kernel (*look)(uint32_t)) {
    while (g_spu_trampoline_fn && !g_exit) {
        kernel tf = g_spu_trampoline_fn;
        g_spu_trampoline_fn = 0;
        g_spu_recent[g_spu_recent_n++ & 255] = (uint32_t)(c->pc & SPU_LS_MASK);
        c->steps++;
        if (c->int_enable && (c->event_status & c->event_mask)) {
            g_spu_trampoline_fn = tf; g_exit = 0xEEEEEEEEu; return;
        }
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
static void reset(spu_context* c, int i, int irq, int slot) {
    memset(c, 0, sizeof *c);
    c->ls = ls[i];
    memcpy(c->gpr, state, 2048);
    memcpy(c->ls, state+2048, 262144);
    c->resident_code[0].lsa = 0x4000; c->resident_code[0].size = slot ? 0x20000 : 0x8000;
    c->resident_code[0].image_id = 51;
    if (irq) { c->int_enable = 1; c->event_status = c->event_mask = 2; }
    g_spu_recent_n = 0; memset(g_spu_recent, 0, sizeof g_spu_recent);
    g_spu_trampoline_fn = 0; g_exit = 0;
}
typedef struct { uint32_t exit, n, ring[256]; kernel pending; } after;
static unsigned long long run(kernel fn, kernel (*look)(uint32_t), spu_context* c, int i, int irq, int slot, after* o) {
    reset(c, i, irq, slot);
    _mm_lfence();
    unsigned long long t = __rdtsc();
    _mm_lfence();
    fn(c);
    drain(c, look);
    _mm_lfence();
    t = __rdtsc() - t;
    o->exit = g_exit; o->n = g_spu_recent_n; o->pending = g_spu_trampoline_fn;
    memcpy(o->ring, g_spu_recent, sizeof o->ring);
    return t;
}
static int same(kernel ra, kernel rb, after* x, after* y) {
    /* A pending transfer to an exit stub is the same exit on both sides. */
    if (memcmp(a.gpr, b.gpr, 2048) || memcmp(a.ls, b.ls, 262144) || a.pc != b.pc || a.steps != b.steps ||
        x->exit != y->exit || x->n != y->n || memcmp(x->ring, y->ring, sizeof x->ring)) return 0;
    return (x->pending == 0) == (y->pending == 0);
}
static int cmp(const void* p, const void* q) {
    unsigned long long x = *(const unsigned long long*)p, y = *(const unsigned long long*)q;
    return (x > y) - (x < y);
}
int main(int argc, char** argv) {
    if (!w4r_supported()) return 2;
    for (int n = 1; n < argc; n++) {
        FILE* f = fopen(argv[n], "rb");
        char magic[8]; unsigned h[4];
        if (!f || fread(magic, 1, 8, f) != 8 || memcmp(magic, "SPUCAP1", 8) || fread(h, 4, 4, f) != 4 ||
            fread(state, 1, sizeof state, f) != sizeof state || fgetc(f) != EOF) return 3;
        fclose(f);
        kernel ref = ref_look(h[0]), reg = reg_look(h[0]);
        if (!ref || !reg) return 4;
        /* modes: 0 timed, 1 interrupt pending, 2 switch off, 3 slot too small */
        for (int mode = 0; mode < 4; mode++) {
            const int reps = mode ? 1 : 31;
            _putenv(mode == 2 ? "GT5P_W4_REGION=0" : "GT5P_W4_REGION=1");
            w4r_mode_reset();
            unsigned long long x[31], y[31];
            after ox, oy;
            for (int j = 0; j < reps; ++j) {
                x[j] = run(ref, ref_look, &a, 0, mode == 1, mode != 3, &ox);
                y[j] = run(reg, reg_look, &b, 1, mode == 1, mode != 3, &oy);
                if (!same(ref, reg, &ox, &oy)) {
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


def build(source, name):
    fns = gen.functions(source)
    region = gen.Region(name, source)
    code, lo, hi = region.generate()
    members = region.members
    called = set()
    ref_blocks, reg_blocks = [], []
    for pc in members:
        start, end, _ = fns[pc]
        # The regpromo copies are not built here; GT5P_RP_MODE() is 0 (their default).
        text = "\n".join(l for l in source[start:end].split("\n") if not gen.HOOKS[0].fullmatch(l.strip()))
        called |= set(re.findall(gen.FN + r"([0-9A-F]{4,5})", text))
        ref_blocks.append(re.sub(gen.FN + r"([0-9A-F]{4,5})", r"ref_\1", text).replace("void ref_", "static void ref_", 1))
        head = text.index("{\n") + 2
        reg_blocks.append(text[:head] + gen.hook(name, pc, lo, hi) + text[head:])
    outside = sorted(called - set(members))
    stubs = [f"static void ref_{pc}(spu_context* c) {{ (void)c; g_exit = 0x{pc}u; }}\n"
             f"void {gen.FN}{pc}(spu_context* c) {{ (void)c; g_exit = 0x{pc}u; }}" for pc in outside]
    decls = [f"static void ref_{pc}(spu_context* c);" for pc in members]
    decls += [f"void {gen.FN}{pc}(spu_context* c);" for pc in members]
    look = lambda prefix, nm: (f"static kernel {nm}(uint32_t pc) {{ switch (pc) {{"
                               + "".join(f" case 0x{pc}: return {prefix}{pc};" for pc in members)
                               + " default: return 0; } }")
    prelude = gen.PRELUDE.replace("    static volatile int mode;\n", "")
    prelude = prelude.replace("static int w4r_mode(void) {", "static volatile int mode;\nstatic void w4r_mode_reset(void) { mode = 0; }\nstatic int w4r_mode(void) {")
    prelude = prelude.replace('if (m > 0) fprintf(stderr, "[w4-region] enabled\\n");', "")
    return "\n".join(['#include "spu_recomp.h"', '#include "spu_helpers.h"', "#include <string.h>",
                      "#define GT5P_RP_MODE() 0", "#define GT5P_HOOK_FUSED 0", "static uint32_t g_exit;"]
                     + decls + [prelude, code] + stubs + ref_blocks + reg_blocks
                     + ["typedef void (*kernel)(spu_context*);", look("ref_", "ref_look"), look(gen.FN, "reg_look"),
                        DRIVER.replace("static uint32_t g_exit;\n", "").replace("typedef void (*kernel)(spu_context*);\n", "", 1)])


def states(path, members):
    return [f for pc in members for f in sorted(path.glob(pc + "-*.bin"))]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    for name in ("lift", "runtime", "captures"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--region", default="pack")
    args = parser.parse_args()
    source = args.lift.read_text(encoding="utf-8")
    patched = gen.patch(source, [args.region])
    try:
        gen.patch(patched, [args.region])
        raise AssertionError("patched twice")
    except ValueError:
        pass
    members = gen.REGIONS[args.region]
    inputs = states(args.captures.resolve(), members)
    if not inputs:
        sys.exit("no states at region members")
    with tempfile.TemporaryDirectory() as td:
        src = Path(td) / "bench.c"
        src.write_text(build(source, args.region))
        rt = args.runtime.resolve()
        subprocess.run([CLANG, "/nologo", "/O2", "/std:c17", "-msse4.1", "/clang:-ffp-contract=off",
                        "/clang:-fno-strict-aliasing", "/DSPU_CODEGEN_HELPERS", "/DSPU_LS_NO_PROBES",
                        "/D_CRT_SECURE_NO_WARNINGS", "/I" + str(args.lift.parent), "/I" + str(rt / "runtime/spu"),
                        "/I" + str(rt / "include"), str(src)],
                       env=dict(os.environ, **env_vc()), cwd=td, check=True)
        rows = ""
        for start in range(0, len(inputs), 64):
            result = subprocess.run([Path(td) / "bench.exe", *map(str, inputs[start:start + 64])],
                                    text=True, stdout=subprocess.PIPE, timeout=120)
            if result.returncode:
                sys.exit(f"region check failed with status {result.returncode} at batch {start}")
            rows += result.stdout
    seen, exits, steps, ticks = set(), {}, 0, [0, 0]
    for row in rows.splitlines():
        pc, x, y, n, ex, *ring = row.split()
        ticks[0] += int(x); ticks[1] += int(y); steps += int(n)
        exits[ex] = exits.get(ex, 0) + 1
        seen |= {r.upper() for r in ring}
    count = len(rows.splitlines())
    print(f"{args.region}: {count} states exact in 4 modes; {steps / count:.1f} hops per state; exits {exits}")
    print(f"members reached by a hop: {sorted(seen & set(members))}")
    print(f"summed median TSC {ticks[0]} -> {ticks[1]} ({ticks[0] / ticks[1]:.2f}x, entry and exit included)")


if __name__ == "__main__":
    main()
