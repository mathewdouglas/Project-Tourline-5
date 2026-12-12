"""Generate private W4 unpack specializations from the 01.04 lift.

Only 96A0 and 9E10 are installed. They have direct back edges and no calls,
interrupt checks, or branches inside the loop. 9500 and CD30 are single
blocks measured offline up to their first computed branch.
"""
import argparse
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[2]
HEADER = ROOT / "src/gt5p_w4_unpack.h"
LOOPS = {"9500": None, "96A0": 31, "9E10": 41, "CD30": None}
REG = re.compile(r"ctx->gpr\[(\d+)\]")


def extract(source, pc):
    start = source.index("void gt5p_b0196FF40_spu_func_0000" + pc + "(spu_context* ctx) {")
    fn = source[start:source.index("\n}", start)]
    if pc == "9500":
        begin = fn.index("        ctx->gpr[54] = spu_csflt")
    elif pc == "CD30":
        begin = fn.index("        ctx->gpr[91] = spu_fma")
    else:
        begin = fn.index("\n", fn.index("loc_0000" + pc + ":")) + 1
    if pc == "9500":
        branch = "        if (ctx->gpr[31]._u32[0] != 0)"
    elif pc == "CD30":
        branch = "        ctx->pc = ctx->gpr[100]._u32[0];"
    else:
        branch = f"        if (ctx->gpr[{LOOPS[pc]}]._u32[0] != 0) goto loc_0000{pc};"
    end = fn.index(branch, begin)
    return start + begin, fn[begin:end], branch


def generate(pc, body):
    writes = set()
    reads = set()
    for line in body.splitlines():
        if line.strip() in ("/* nop */;", "/* branch hint (ignored) */;"):
            continue
        match = re.fullmatch(
            r" +(?:ctx->gpr\[(\d+)\] = )?spu_(a|ai|andi|and|shl|rot|selb|csflt|shufb|fma|ori|"
            r"ls_read128|ls_write128|fi|fm|fms|fnms|frsqest|rotqby|rotqbyi)\(([^();]+)\);", line)
        if not match or (match[1] is None) != (match[2] == "ls_write128"):
            raise ValueError(f"unexpected {pc} instruction: {line}")
        reads.update(set(REG.findall(match[3])) - writes)
        if match[1]:
            writes.add(match[1])
    local = REG.sub(r"r\1", body)
    for old, new in (("spu_shl", "w4_shl"), ("spu_rot", "w4_rot"),
                     ("spu_shufb", "w4_shuffle"), ("spu_fma", "w4_madd")):
        local = local.replace(old + "(", new + "(")
    lines = ['__attribute__((target("avx2,no-fma"), noinline))',
             f'static void unpack_{pc}(spu_context* ctx) {{']
    for n in sorted(reads | writes, key=int):
        init = f" = ctx->gpr[{n}]" if n in reads else ""
        lines.append(f"    u128 r{n}{init};")
    if LOOPS[pc]:
        lines.extend(["    do {", local, f"    }} while (r{LOOPS[pc]}._u32[0]);"])
    else:
        lines.append(local)
    lines.extend(f"    ctx->gpr[{n}] = r{n};" for n in sorted(writes, key=int))
    return "\n".join(lines + ["}"])


def patch(source):
    """Patch a private baseline lift copy. Preserve original fallback and tails."""
    if "unpack_enabled(" in source:
        raise ValueError("already patched")
    helpers = [HEADER.read_text(), r"""
#if !defined(SPU_LS_NO_PROBES) || defined(__FMA__) || defined(SPU_FMA_LIBM)
#error W4 unpack requires the no-probe, double-intermediate lift
#endif
#include <stdio.h>
#include <stdlib.h>
__attribute__((target("xsave"), noinline))
static int unpack_supported(void) {
    int cpu[4];
    __cpuidex(cpu, 1, 0);
    if ((cpu[2] & 0x18000000) != 0x18000000 || (_xgetbv(0) & 6) != 6) return 0;
    __cpuidex(cpu, 7, 0);
    return (cpu[1] & 32) != 0;
}
static int unpack_enabled(void) {
    static __declspec(thread) int mode;
    if (!mode) {
        const char* e = getenv("GT5P_W4_UNPACK");
        mode = e && !strcmp(e,"1") && unpack_supported() ? 1 : -1;
        if (mode > 0) fprintf(stderr,"[w4-unpack] enabled\n");
    }
    return mode > 0;
}
"""]
    for pc in ("96A0", "9E10"):
        begin, body, branch = extract(source, pc)
        helpers.append(generate(pc, body))
        label = f"loc_0000{pc}:"
        fn = source[source.rindex("void gt5p_b0196FF40_spu_func_", 0, begin):source.index("\n}", begin)]
        if fn.count(label) != 1 or fn.count("goto " + label[:-1]) != 1:
            raise ValueError(f"unexpected entry into {pc}")
        start = source.rindex(label, 0, begin)
        end = begin + len(body) + len(branch)
        source = (source[:start] + f"        if (unpack_enabled()) unpack_{pc}(ctx);\n"
                  + "        else {\n" + source[start:end] + "\n        }" + source[end:])
    anchor = source.index("void gt5p_b0196FF40_spu_func_000096A0(spu_context* ctx) {")
    return source[:anchor] + "\n".join(helpers) + "\n" + source[anchor:]


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("lift", type=Path)
    parser.add_argument("output", type=Path, help="new private C file, compile with original include paths")
    args = parser.parse_args()
    result = patch(args.lift.read_text(encoding="utf-8"))
    with args.output.open("x", encoding="utf-8") as f:
        f.write(result)
