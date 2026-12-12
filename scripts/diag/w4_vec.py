"""Private W4 vertex/packing helper copies for the 01.04 b0196FF40 lift.

Every lifted function that starts in LS 0xB800-0xD400 and uses a helper
from src/gt5p_w4_vec.h gets a copy, compiled for AVX2 without FMA, in which
those helpers are the exact AVX2 versions. The copy is the lifted function
otherwise: same statements, same order, same exits (tail calls go to the
original functions, so control flow, trampoline hops, interrupt checks,
DMA and channel calls are unchanged). The original function's entry calls
its copy, after the regpromo and native skin hooks, only when
GT5P_W4_VEC=1 and the CPU and OS support AVX2; otherwise nothing changes.

    python scripts/diag/w4_vec.py <spu_recomp.c> <new private copy.c>
"""
import argparse
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[2]
HEADER = ROOT / "src/gt5p_w4_vec.h"
FN = "gt5p_b0196FF40_spu_func_0000"
LO, HI = 0xB800, 0xD400
# The second packing format's loop (BC40-BD98) measured 0.97-0.98x offline
# with copies (shlqby/rotqmby only); its functions stay as lifted.
EXCLUDE = {"BC40", "BCA8", "BD98"}
SUBST = ("spu_fma", "spu_fms", "spu_fnms", "spu_shlqby", "spu_rotqmby")
LEAD = re.compile(r"\{ const int _(?:rpm|r) = (?:GT5P_RP_MODE\(\)|gt5p_skin_(?:blk|post)\(ctx, GT5P_HOOK_FUSED\));.*"
                  r"\} /\* spu_(?:regpromo|native_patch) \*/")

PRELUDE = r"""
#if !defined(SPU_LS_NO_PROBES) || defined(__FMA__) || defined(SPU_FMA_LIBM)
#error W4 vec requires the no-probe, double-intermediate lift
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
__attribute__((target("xsave"), noinline))
static int w4v_supported(void) {
    int cpu[4];
    __cpuidex(cpu, 1, 0);
    if ((cpu[2] & 0x18000000) != 0x18000000 || (_xgetbv(0) & 6) != 6) return 0;
    __cpuidex(cpu, 7, 0);
    return (cpu[1] & 32) != 0;
}
static volatile int w4v_mode;
static __declspec(noinline) int w4v_init(void) {
    const char* e = getenv("GT5P_W4_VEC");
    const int m = e && !strcmp(e, "1") && w4v_supported() ? 1 : -1;
    if (m > 0 && w4v_mode == 0) fprintf(stderr, "[w4-vec] enabled\n");
    w4v_mode = m;
    return m;
}
#define W4V_ON() ((w4v_mode ? w4v_mode : w4v_init()) > 0)
"""


def functions(source):
    out = {}
    for m in re.finditer(r"^void " + FN + r"([0-9A-F]{4,5})\(spu_context\* ctx\) \{\n(.*?)\n\}", source, re.M | re.S):
        out[m[1]] = (m.start(), m.end(), m[2])
    return out


def selected(source):
    fns = functions(source)
    # A function with another native hook (C440's packer) keeps it in front.
    return {pc: v for pc, v in fns.items() if LO <= int(pc, 16) < HI and pc not in EXCLUDE
            and any(re.search(r"\b" + s + r"\(", v[2]) for s in SUBST)
            and "spu_native_patch" not in "\n".join(split(v[2])[1])}


def split(body):
    """The leading hook lines and the rest of a function body."""
    lines = body.split("\n")
    n = 0
    while n < len(lines) and LEAD.fullmatch(lines[n].strip()):
        n += 1
    return lines[:n], lines[n:]


def copy(pc, body):
    _, rest = split(body)
    text = "\n".join(rest)
    for s in SUBST:
        text = re.sub(r"\b" + s + r"\(", "w4v_" + s[4:] + "(", text)
    return f'__attribute__((target("avx2,no-fma"))) static void w4v_{pc}(spu_context* ctx) {{\n{text}\n}}'


def patch(source):
    if "W4V_ON()" in source:
        raise ValueError("already patched")
    sel = selected(source)
    if not sel:
        raise ValueError("no functions selected")
    copies = [copy(pc, v[2]) for pc, v in sel.items()]
    for pc in sorted(sel, key=lambda p: sel[p][0], reverse=True):
        start, end, body = sel[pc]
        lead, rest = split(body)
        hook = f"        if (W4V_ON()) {{ __attribute__((musttail)) return w4v_{pc}(ctx); }} /* w4_vec */"
        source = source[:start] + source[start:end].replace(body, "\n".join(lead + [hook] + rest), 1) + source[end:]
    first = min(v[0] for v in sel.values())
    decls = "".join(f"void {FN}{pc}(spu_context* ctx);\n" for pc in functions(source))
    block = "\n".join([HEADER.read_text(), PRELUDE, decls] + copies) + "\n"
    return source[:first] + block + source[first:], sorted(sel)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("lift", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    result, names = patch(args.lift.read_text(encoding="utf-8"))
    with args.output.open("x", encoding="utf-8") as f:
        f.write(result)
    print(f"{len(names)} functions: {' '.join(names)}")
