"""Offline b0196FF40 C318 and CD30 parity and TSC benchmark (clang-cl).

Run python scripts/test/native_w4_pack.py on the private 01.04 host.
Measures one entry to its next indirect branch, plus C318 with direct
back-edges enabled. For each capture, time 61 alternating pairs of batches
of eight independent copies. Report the mean of the per-capture medians in
TSC ticks per call. Timings exclude state reset and guest dispatch. The
SPUCAP1 format omits interrupt state, so test enabled interrupts separately.
"""
import argparse
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
sys.dont_write_bytecode = True
sys.path.insert(0, str(ROOT / "scripts/diag"))
from cwake_build import CLANG, env_vc

RELEASE = Path("D:/pt5-release")
LIFT = RELEASE / "0.5.1-rc-104-gen/src/generated/spu_lifted/b0196FF40/spu_recomp.c"
PREFIX = "gt5p_b0196FF40_spu_func_0000"

PRELUDE = r"""
#include "spu_context.h"
#include "spu_helpers.h"
#include <intrin.h>
#if defined(__FMA__) || defined(SPU_FMA_LIBM) || defined(__AVX2__)
#error Reference requires the SSE4.1 double-intermediate build
#endif
SPU_THREAD_LOCAL void (*g_spu_trampoline_fn)(spu_context*);
SPU_THREAD_LOCAL uint32_t g_spu_recent[256], g_spu_recent_n;
volatile int g_spu_fast = 1, g_yz_lockstep_on = 0, g_spu_tlc_fast = 1;
unsigned g_spu_stack_reset_n = 0;
volatile unsigned g_spu_gate = 1; /* the separate tests run */
void* volatile g_pm_flow_ctx = 0;
volatile int g_spu_task_any = 0;
int g_spu_ib_direct;
int spu_ib_direct_init(void) { abort(); }
void spu_indirect_branch(spu_context* c) { abort(); }
int gt5p_native_w4_c318(spu_context*);
int gt5p_native_w4_cd30(spu_context*);
#define GT5P_HOOK_FUSED 0
static int gt5p_skin_post(spu_context *c, int fused) { return 0; }
"""


def lifted(source):
    """Keep default regpromo-off bodies including the real indirect-branch code."""
    pcs = ("C318", "C324", "C35C", "CD30")
    bodies = []
    for pc in pcs:
        pattern = rf"^void {PREFIX}{pc}\(spu_context\* ctx\) \{{\n.*?^\}}"
        body, = re.findall(pattern, source, re.M | re.S)
        bodies.append("\n".join(line for line in body.splitlines() if "/* spu_regpromo */" not in line))
    names = sorted(set(re.findall(PREFIX + r"[0-9A-F]+", "\n".join(bodies))))
    for name in names:
        # No transfer out of the tested region may be executed.
        suffix = ";" if name[len(PREFIX):] in pcs else " { abort(); }"
        yield f"void {name}(spu_context* ctx){suffix}"
    yield from bodies


DRIVER = r"""
typedef void (*reference)(spu_context*);
typedef int (*hook)(spu_context*);
static spu_context a, b;
static unsigned char ls[2][SPU_LS_SIZE], state[2048+SPU_LS_SIZE];
static unsigned pc;
static void reset(spu_context *ctx, int index) {
    ctx->ls = ls[index];
    ctx->pc = pc;
    ctx->int_enable = ctx->steps = 0;
    /* Include the back edge only. Stop at the first branch out of C318. */
    ctx->resident_code[0].image_id = 1;
    ctx->resident_code[0].lsa = 0xc318;
    ctx->resident_code[0].size = 0xc440-0xc318;
    memcpy(ctx->ls, state+2048, SPU_LS_SIZE);
    memcpy(ctx->gpr, state, 2048);
    g_spu_trampoline_fn = NULL;
    g_spu_recent_n = 0;
    memset(g_spu_recent,0,sizeof g_spu_recent);
}
static void fail(const char *path, const char *why) {
    fprintf(stderr, "%s: %s pc=%llx/%llx steps=%u/%u\n", path, why,
            (unsigned long long)a.pc, (unsigned long long)b.pc, (unsigned)a.steps, (unsigned)b.steps);
    for (int i=0; i<128; i++) {
        if (memcmp(&a.gpr[i], &b.gpr[i], 16)) {
            fprintf(stderr, "r%d", i);
            for (int j=0; j<4; ++j)
                fprintf(stderr, " %08x/%08x", a.gpr[i]._u32[j], b.gpr[i]._u32[j]);
            fprintf(stderr, "\n");
        }
    }
    for (int i=0; i<SPU_LS_SIZE; i++) if (a.ls[i] != b.ls[i]) {
        fprintf(stderr, "LS %x: %02x/%02x\n", i, a.ls[i], b.ls[i]); break;
    }
    exit(1);
}
static void decline(hook fn, int mode, const char *path) {
    reset(&a, 0); reset(&b, 1);
    if (mode == 1 || mode == 2) {
        b.int_enable = 1;
        b.event_mask = b.event_status = mode == 2 ? 2 : 0;
    }
    if (mode == 3) b.gpr[pc == 0xc318 ? 39 : 113]._u32[0] = 0;
    if (mode == 4) b.pc += 4;
    if (mode == 5) b.gpr[pc == 0xc318 ? 21 : 8]._u32[0] = 0xffffffff;
    a = b;
    a.ls = ls[0];
    if (fn(&b) || g_spu_trampoline_fn || g_spu_recent_n || b.ls != ls[1] ||
        memcmp(a.ls,b.ls,SPU_LS_SIZE)) fail(path, "decline");
    a.ls = b.ls;
    if (memcmp(&a,&b,sizeof a)) fail(path, "decline changed context");
    b.event_status = b.event_mask = 0;
}
static unsigned long long ticks(void) {
    _mm_lfence();
    unsigned long long t = __rdtsc();
    _mm_lfence();
    return t;
}
static int cmp(const void *p, const void *q) {
    unsigned long long x=*(const unsigned long long*)p, y=*(const unsigned long long*)q;
    return (x>y)-(x<y);
}
/* Batch independent copies of the same capture to amortize the fences.
 * Restore exactly the LS cache lines changed by the reference, outside
 * timing. Every copy starts from the original state, including aliases. */
enum { BATCH=8 };
static spu_context batch[BATCH];
static unsigned char images[BATCH][SPU_LS_SIZE+192];
static unsigned dirty[SPU_LS_SIZE/64];
static void throughput(reference ref, hook fn, const char *path, int direct) {
    int n=0;
    for (int i=0; i<SPU_LS_SIZE; i+=64)
        if (memcmp(a.ls+i,state+2048+i,64)) dirty[n++]=i;
    for (int i=0; i<BATCH; ++i) {
        batch[i].ls = images[i];
        batch[i].resident_code[0] = a.resident_code[0];
        memcpy(images[i], state+2048, SPU_LS_SIZE);
    }
    enum { REPS=61 };
    unsigned long long x[REPS], y[REPS];
    for (int j=-2; j<REPS; ++j) {
        for (int k=0; k<2; ++k) {
            for (int i=0; i<BATCH; ++i) {
                memcpy(batch[i].gpr,state,2048);
                batch[i].pc = pc;
                batch[i].steps = 0;
                for (int q=0; q<n; ++q)
                    memcpy(images[i]+dirty[q],state+2048+dirty[q],64);
            }
            g_spu_recent_n = 0;
            int native = k == (j&1);
            int taken = 0;
            unsigned long long t = ticks();
            if (native) {
                for (int i=0; i<BATCH; ++i) taken += fn(&batch[i]);
            } else {
                for (int i=0; i<BATCH; ++i) ref(&batch[i]);
            }
            t = ticks()-t;
            if (native && taken != BATCH) { fprintf(stderr, "%s: batch fallback\n",path); exit(2); }
            if (j>=0) (native ? y : x)[j] = t;
            if (j == -2 || j == REPS-1) {
                for (int i=0; i<BATCH; ++i) {
                    if (batch[i].pc != a.pc || batch[i].steps != a.steps ||
                        memcmp(batch[i].gpr,a.gpr,2048) || memcmp(images[i],a.ls,SPU_LS_SIZE)) {
                        fprintf(stderr,"%s: batch mismatch\n",path); exit(3);
                    }
                }
            }
        }
    }
    qsort(x,REPS,sizeof *x,cmp); qsort(y,REPS,sizeof *y,cmp);
    printf("%04X %d %.3f %.3f\n",pc,direct,(double)x[REPS/2]/BATCH,(double)y[REPS/2]/BATCH);
}
static void compare(reference ref, hook fn, const char *path, int direct, int timed) {
    g_spu_ib_direct = direct;
    uint32_t ring[256];
    reset(&a,0);
    ref(&a);
    unsigned nr = g_spu_recent_n;
    memcpy(ring,g_spu_recent,sizeof ring);
    if (g_spu_trampoline_fn != spu_indirect_branch) { fprintf(stderr,"bad reference exit\n"); exit(3); }
    reset(&b,1);
    if (!fn(&b)) { fprintf(stderr,"%s: unexpected fallback\n",path); exit(2); }
    if (g_spu_trampoline_fn != spu_indirect_branch || nr != g_spu_recent_n ||
        memcmp(ring,g_spu_recent,sizeof ring) || a.pc != b.pc || a.steps != b.steps ||
        memcmp(a.gpr,b.gpr,2048) || memcmp(a.ls,b.ls,SPU_LS_SIZE)) fail(path, "parity");
    if (timed) throughput(ref,fn,path,direct);
}
int main(int argc, char **argv) {
    int on = strcmp(argv[1],"on") == 0;
    for (int i=2; i<argc; i++) {
        FILE *f = fopen(argv[i],"rb");
        char magic[8]; unsigned h[4];
        if (!f || fread(magic,1,8,f)!=8 || memcmp(magic,"SPUCAP1",8) ||
            fread(h,4,4,f)!=4 || h[0]!=h[1] || fread(state,1,sizeof state,f)!=sizeof state ||
            fgetc(f)!=EOF) return 4;
        fclose(f);
        pc = h[0];
        if (pc!=0xc318 && pc!=0xcd30) return 5;
        hook fn = pc==0xc318 ? gt5p_native_w4_c318 : gt5p_native_w4_cd30;
        reference ref = pc==0xc318 ? gt5p_b0196FF40_spu_func_0000C318 : gt5p_b0196FF40_spu_func_0000CD30;
        if (!on) { decline(fn,0,argv[i]); continue; }
        for (int mode=1; mode<=5; ++mode) decline(fn,mode,argv[i]);
        compare(ref,fn,argv[i],0,1);
        if (pc==0xc318) {
            compare(ref,fn,argv[i],1,1);
            /* Force all four final store counts and vary clamping/rounding
             * at the boundary, including the unused NaNs seen in the drain. */
            const uint32_t lanes[] = {0,0x80000000,0x3f000000,0x3effffff,
                0x3f000001,0x3f800000,0xbf800000,0x40000000,0x7f800000,0xff800000,
                0xffffffff,0x7fc00000,0x7f7fffff,1,0x3e800000,0x3f400000};
            uint32_t one=1;
            memcpy(state+39*16,&one,4);
            memcpy(state+56*16,lanes,sizeof lanes);
            for (uint32_t n=0; n<4; ++n) {
                memcpy(state+30*16,&n,4);
                compare(ref,fn,argv[i],0,0);
            }
        } else {
            /* Captures often have nearly identity rows. Exercise dense,
             * distinct affine matrices and all eight dispatch selectors. */
            uint32_t seed = i, stream;
            memcpy(&stream,state+7*16,4);
            for (int row=83; row<=96; ++row) {
                if (row==91 || row==92) continue;
                for (int col=0; col<4; ++col) {
                    seed = seed*1664525u+1013904223u;
                    uint32_t v = (seed & 0x807fffffu) | ((123+((seed>>24)&7))<<23);
                    memcpy(state+row*16+4*col,&v,4);
                }
            }
            for (int k=0; k<16; k+=2) {
                state[2048+stream+3] = (unsigned char)k;
                compare(ref,fn,argv[i],0,0);
            }
        }
    }
    return 0;
}
"""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--lift", type=Path, default=LIFT)
    parser.add_argument("--runtime", type=Path, default=RELEASE / "rt-perf")
    parser.add_argument("--captures", type=Path, default=Path("D:/pt5-geom104/unpackcap"))
    args = parser.parse_args()
    inputs = {}
    for pc in ("C318", "CD30"):
        files = sorted(args.captures.resolve().glob(f"{pc}-*.bin"))
        if len(files) != 96:
            sys.exit(f"{pc}: expected 96 captures, found {len(files)}")
        inputs[pc] = files
    runtime = args.runtime.resolve()
    with tempfile.TemporaryDirectory() as td:
        src = Path(td) / "bench.c"
        src.write_text("\n".join([PRELUDE, *lifted(args.lift.read_text(encoding="utf-8")), DRIVER]))
        subprocess.run([CLANG, "/nologo", "/O2", "/Ob2", "/DNDEBUG", "/std:c17", "-msse4.1",
                        "-mno-fma", "/clang:-ffp-contract=off", "/DSPU_CODEGEN_HELPERS",
                        "/DSPU_LS_NO_PROBES", "/D_CRT_SECURE_NO_WARNINGS",
                        "/I" + str(runtime / "runtime/spu"), "/I" + str(runtime / "include"),
                        str(src), str(ROOT / "src/gt5p_native_w4_pack.c"), "/Fe:bench.exe"],
                       env=dict(os.environ, **env_vc()), cwd=td, check=True)
        exe = Path(td) / "bench.exe"
        env = os.environ.copy()
        key = "GT5P_NATIVE_W4_PACK"
        env.pop(key, None)
        for setting in (None, "0", "invalid"):
            if setting is not None:
                env[key] = setting
            subprocess.run([exe, "off", *(paths[0] for paths in inputs.values())], env=env, check=True)
        env[key] = "1"
        for pc, paths in inputs.items():
            result = subprocess.run([exe, "on", *paths], env=env, text=True, stdout=subprocess.PIPE, timeout=120)
            if result.returncode:
                sys.exit(f"{pc} failed with status {result.returncode}")
            rows = [line.split() for line in result.stdout.splitlines()]
            for direct in range(2 if pc == "C318" else 1):
                samples = [(float(x), float(y)) for tag, d, x, y in rows if tag == pc and int(d) == direct]
                if len(samples) != 96:
                    sys.exit(f"wrong number of measurements for {pc}")
                x, y = (sum(col) / len(samples) for col in zip(*samples))
                mode = "direct loop" if direct else "single entry"
                print(f"{pc} {mode}: 96/96 exact, lifted {x:.2f}, native {y:.2f} TSC ticks/call, {x/y:.3f}x")
    print("PASS: full LS, all GPRs, PC, indirect transfer and steps. "
          "1,152 extra cases plus off, interrupt and shape guards clean.")


if __name__ == "__main__":
    main()
