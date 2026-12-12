"""Generate private W4 region functions from the 01.04 b0196FF40 lift.

Measured slower and not used (2026-12-13, docs/progress-gt5.md): on the
captured C318 states the merged packing region ran 0.80-0.84x the lifted
functions offline (scripts/test/w4_region.py), exact in every mode. The hop
it removes is small next to the per-lane scalar helpers, and the merged
function spills. Kept as a record; scripts/diag/w4_vec.py is the follow-up.

A region is a set of lifted functions that call no runtime service other
than local-store reads and writes. The generated function holds the SPU
registers in locals and moves between members without returning to the
trampoline. The arithmetic statements are the lifted ones, unchanged.

Transfers between members:
  - direct musttail transfers become jumps;
  - computed transfers (with or without the spu_ib_direct switch) and
    chained back transfers stay native only when the runtime itself would
    transfer without a trampoline hop: the conditions of spu_ib_direct_ok
    (no pending interrupt, no saved interrupt state, fast paths on) or of
    the chain-back test. The step bookkeeping of spu_ib_direct_ok is kept.
Every other exit writes all changed registers back to the context and then
runs the original exit statement as lifted.

The member function's own entry gains a hook that enters the region only
when GT5P_W4_REGION=1, the CPU has AVX2 (same gate as w4_unpack), the
regpromo copies are off, GT5P_NATIVE_SKIN is not 1 (its hooks at the
member entries are no-ops then), and the code slot covers the region.

python scripts/diag/w4_region.py <spu_recomp.c> <new-private-copy.c> [--regions pack,skin]
"""
import argparse
import os
from pathlib import Path
import re

FN = "gt5p_b0196FF40_spu_func_0000"
REGIONS = {
    "pack": ["B9C0", "BA40", "BAE0", "BB18", "BC40", "BCA8", "BD58", "BD98", "BEC0", "BF40",
             "BFF8", "C038", "C174", "C1C0", "C228", "C27C", "C2B4", "C2D8", "C2EC", "C318",
             "C324", "C35C"],
    "packd": ["C228", "C27C", "C2B4", "C2D8", "C2EC", "C318", "C324", "C35C"],
    "skin": ["C790", "CAB0", "CB18", "CB88", "CB90", "CB98", "CC20", "CCC0", "CCC4", "CCC8",
             "CD30", "CF38", "D098", "D290", "D318"],
}
REG = re.compile(r"ctx->gpr\[(\d+)\]")
IMPURE = {"spu_wrch", "spu_rdch", "spu_rchcnt", "spu_drain_call", "spu_stop", "spu_link",
          "spu_img_restore", "spu_unsupported", "spu_indirect_branch", "spu_ib_direct_ok"}
COND = r"ctx->gpr\[\d+\]\._u(?:32|16|8)\[\d+\] [!=]= 0"
ASSIGN = re.compile(r"ctx->gpr\[(\d+)\] = (spu_[a-z0-9_]+)\((.*)\);")
WRITE = re.compile(r"spu_ls_write128\(ctx, ([^;]*)\);")
DIRECT = re.compile(r"\{ ctx->pc = 0x([0-9A-F]+); __attribute__\(\(musttail\)\) return " + FN + r"([0-9A-F]+)\(ctx\); \}")
CHAIN = re.compile(r"\{ ctx->pc = 0x([0-9A-F]+); if \(__builtin_expect\(!g_spu_chain_back \|\| g_spu_stack_reset_n \|\| "
                   r"\(ctx->int_enable && \(ctx->event_status & ctx->event_mask\)\), 0\)\) \{ g_spu_trampoline_fn = "
                   + FN + r"([0-9A-F]+); return; \} __attribute__\(\(musttail\)\) return " + FN + r"([0-9A-F]+)\(ctx\); \}")
IBD = re.compile(r"\{ const uint32_t _ibt = ctx->gpr\[(\d+)\]\._u32\[0\] & 0x3FFFCu; ctx->pc = ctx->gpr\[\1\]\._u32\[0\]; "
                 r"if \(spu_ib_direct_ok\(ctx, 0x[0-9A-F]+u, _ibt\)\) switch \(_ibt\) \{(?: case 0x[0-9A-F]+u: ctx->pc = 0x[0-9A-F]+; "
                 r"__attribute__\(\(musttail\)\) return " + FN + r"[0-9A-F]+\(ctx\);)* default: break; \} "
                 r"g_spu_trampoline_fn = spu_indirect_branch; return; \} /\* spu_ib_direct \*/")
PLAIN = re.compile(r"ctx->pc = ctx->gpr\[(\d+)\]\._u32\[0\]; g_spu_trampoline_fn = spu_indirect_branch; return;")
HOOKS = (re.compile(r"\{ const int _rpm = GT5P_RP_MODE\(\);.*\} /\* spu_regpromo \*/"),
         re.compile(r"\{ const int _r = gt5p_skin_(?:blk|post)\(ctx, GT5P_HOOK_FUSED\); if \(_r > 0\) \{ SPU_RET\(ctx\); \} "
                    r"if \(_r < 0\) \{ g_spu_trampoline_fn = spu_indirect_branch; return; \} \} /\* spu_native_patch \*/"))


def functions(source):
    out = {}
    for m in re.finditer(r"^void " + FN + r"([0-9A-F]{4,5})\(spu_context\* ctx\) \{\n(.*?)\n\}", source, re.M | re.S):
        out[m[1]] = (m.start(), m.end(), m[2])
    return out


LANE = {"32": "epi32", "16": "epi16", "8": "epi8"}


def local(text, promoted):
    """Promoted registers as __m128i locals (u128 locals spill: spu_region.py
    measured 0.75x); the others stay in ctx->gpr. Helpers still take and
    return u128 through no-op conversions."""
    text = re.sub(r"ctx->gpr\[(\d+)\]\._u(32|16|8)\[(\d+)\]",
                  lambda m: f"((uint{m[2]}_t)_mm_extract_{LANE[m[2]]}(@{m[1]}, {m[3]}))" if m[1] in promoted
                  else m[0].replace("ctx->gpr[", "ctx->@@["), text)
    if m := re.fullmatch(r"ctx->gpr\[(\d+)\] = (.*);", text):
        text = f"@{m[1]} = RX({m[2]});"
    if "._" in REG.sub("", text) and REG.search(text):
        raise ValueError(f"register field use: {text}")
    text = REG.sub(lambda m: f"RU(@{m[1]})" if m[1] in promoted else m[0].replace("ctx->gpr[", "ctx->@@["), text)
    return re.sub(r"@(\d+)", r"r\1", text).replace("ctx->@@[", "ctx->gpr[")


class Region:
    def __init__(self, name, source):
        self.name, self.members = name, REGIONS[name]
        fns = functions(source)
        self.all = list(fns)
        self.bodies = {pc: fns[pc][2] for pc in self.members}
        self.reads, self.writes = set(), set()
        # Registers the region writes are locals; read-only ones stay in the
        # context (fewer values competing for the 16 XMM registers).
        self.promoted = {n for pc in self.members for n in re.findall(r"ctx->gpr\[(\d+)\] = spu_", self.bodies[pc])}
        if os.environ.get("W4R_ALL_REGS") == "1":
            self.promoted = {n for pc in self.members for n in REG.findall(self.bodies[pc])}
        self.lines = {pc: self.translate(pc) for pc in self.members}

    def target(self, pc, reg):
        """A computed transfer: continue natively when the runtime would not hop."""
        cases = "".join(f" case 0x{m}u: W4R_STEP(_t); goto {self.label(m)};" for m in self.members)
        return f"{{ const uint32_t _t = (uint32_t)_mm_cvtsi128_si32(r{reg}) & 0x3FFFCu; if (W4R_FAST(ctx)) switch (_t) {{{cases} default: break; }} }}"

    def label(self, pc):
        return f"L_{pc}"

    def exit(self, text):
        return f"{{ W4R_WB(); {text} }}"

    def translate(self, pc):
        out = [f"{self.label(pc)}:;"]
        body = self.bodies[pc].splitlines()
        first = True
        for raw in body:
            line = raw.strip()
            self.reads.update(REG.findall(line))
            if first and any(h.fullmatch(line) for h in HOOKS):
                continue
            first = False
            if line in ("/* nop */;", "/* branch hint (ignored) */;"):
                continue
            if m := re.fullmatch(r"(loc_[0-9A-F]+):", line):
                out.append(f"{pc}_{m[1]}:;")
                continue
            if m := re.fullmatch(r"if \((" + COND + r")\) goto (loc_[0-9A-F]+);", line):
                out.append(f"if ({local(m[1], self.promoted)}) goto {pc}_{m[2]};")
                continue
            if m := re.fullmatch(r"goto (loc_[0-9A-F]+);", line):
                out.append(f"goto {pc}_{m[1]};")
                continue
            cond = None
            if m := re.fullmatch(r"if \((" + COND + r")\) \{ (.*) \}", line):
                cond, line = m[1], m[2]
            stmt = self.statement(pc, line)
            out.append(f"if ({local(cond, self.promoted)}) {{ {stmt} }}" if cond else stmt)
        return out

    def statement(self, pc, line):
        if m := ASSIGN.fullmatch(line):
            if m[2] in IMPURE or m[2].startswith("spu_func_"):
                raise ValueError(f"{pc}: impure call {line}")
            args = m[3]
            if "ctx" in REG.sub("", args) and not re.fullmatch(r"ctx, [^;]*", args) or \
                    re.fullmatch(r"ctx, [^;]*", args) and m[2] != "spu_ls_read128":
                raise ValueError(f"{pc}: context use {line}")
            self.writes.add(m[1])
            return local(line, self.promoted)
        if WRITE.fullmatch(line):
            return local(line, self.promoted)
        if line == "SPU_RET(ctx);":
            return self.exit(line)
        if m := DIRECT.fullmatch(line):
            if m[1] != m[2]:
                raise ValueError(f"{pc}: {line}")
            return f"goto {self.label(m[1])};" if m[1] in self.members else self.exit(line)
        if m := CHAIN.fullmatch(line):
            if not m[1] == m[2] == m[3]:
                raise ValueError(f"{pc}: {line}")
            if m[1] in self.members:
                return f"if (W4R_CHAIN(ctx)) goto {self.label(m[1])}; " + self.exit(line)
            return self.exit(line)
        if m := IBD.fullmatch(line):
            return self.target(pc, m[1]) + " " + self.exit(line)
        if m := PLAIN.fullmatch(line):
            return self.target(pc, m[1]) + " " + self.exit(line)
        raise ValueError(f"{pc}: unexpected statement {line}")

    def generate(self):
        regs = sorted(self.reads, key=int)
        wb = " ".join(f"ctx->gpr[{n}] = RU(r{n});" for n in sorted(self.writes, key=int))
        entries = "\n".join(f"    case 0x{pc}: goto {self.label(pc)};" for pc in self.members)
        lines = [f"#define W4R_WB() do {{ {wb} }} while (0)",
                 f"static __declspec(noinline) void w4r_{self.name}(spu_context* ctx) {{"]
        lines += [f"    __m128i r{n} = RX(ctx->gpr[{n}]);" for n in regs if n in self.promoted]
        lines += ["    switch (w4r_entry) {", entries, "    default: __builtin_unreachable();", "    }"]
        for pc in self.members:
            lines += ["    " + x for x in self.lines[pc]]
        lines += ["}", "#undef W4R_WB"]
        starts = sorted(int(pc, 16) for pc in self.all)
        top = max(int(pc, 16) for pc in self.members)
        lo, hi = min(int(pc, 16) for pc in self.members), next(a for a in starts if a > top)
        return "\n".join(lines), lo, hi


PRELUDE = r"""
#if !defined(SPU_LS_NO_PROBES)
#error W4 region requires the no-probe lift
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <smmintrin.h>
static inline u128 RU(__m128i x) { u128 r; memcpy(&r, &x, 16); return r; }
static inline __m128i RX(u128 x) { __m128i r; memcpy(&r, &x, 16); return r; }
static __declspec(thread) unsigned w4r_entry;
/* The tests in spu_ib_direct_ok (spu_context.h) other than its switch. */
#define W4R_FAST(ctx) (g_spu_fast && !g_yz_lockstep_on && g_spu_tlc_fast > 0 && !g_spu_stack_reset_n && \
    g_pm_flow_ctx != (void*)(ctx) && !(ctx)->irq_saved && !g_spu_task_any && \
    !((ctx)->int_enable && ((ctx)->event_status & (ctx)->event_mask)))
#define W4R_STEP(t) do { g_spu_recent[g_spu_recent_n++ & 255] = (t); (ctx)->steps++; } while (0)
#define W4R_CHAIN(ctx) (g_spu_chain_back && !g_spu_stack_reset_n && \
    !((ctx)->int_enable && ((ctx)->event_status & (ctx)->event_mask)))
__attribute__((target("xsave"), noinline))
static int w4r_supported(void) {
    int cpu[4];
    __cpuidex(cpu, 1, 0);
    if ((cpu[2] & 0x18000000) != 0x18000000 || (_xgetbv(0) & 6) != 6) return 0;
    __cpuidex(cpu, 7, 0);
    return (cpu[1] & 32) != 0;
}
static int w4r_mode(void) {
    static volatile int mode;
    int m = mode;
    if (!m) {
        const char* e = getenv("GT5P_W4_REGION");
        const char* s = getenv("GT5P_NATIVE_SKIN");
        m = e && !strcmp(e, "1") && !(s && !strcmp(s, "1")) && !spu_tailret_enabled() && w4r_supported() ? 1 : -1;
        if (m > 0) fprintf(stderr, "[w4-region] enabled\n");
        mode = m;
    }
    return m;
}
/* The code slot that holds the entry must hold the whole region (the
 * resident check of spu_ib_direct_ok, made once: no member loads code). */
static inline int w4r_resident(spu_context* ctx, uint32_t lo, uint32_t hi) {
    for (unsigned s = 0; s < 4; ++s) {
        const uint32_t base = ctx->resident_code[s].lsa, n = ctx->resident_code[s].size;
        if (ctx->resident_code[s].image_id && lo - base < n) return hi - base <= n;
    }
    return 0;
}
"""


def hook(name, pc, lo, hi):
    return (f"        if (w4r_mode() > 0 && GT5P_RP_MODE() == 0 && w4r_resident(ctx, 0x{lo:X}u, 0x{hi:X}u)) "
            f"{{ w4r_entry = 0x{pc}; __attribute__((musttail)) return w4r_{name}(ctx); }} /* w4_region */\n")


def patch(source, names):
    if "/* w4_region */" in source:
        raise ValueError("already patched")
    blocks, hooks = [PRELUDE], {}
    for name in names:
        region = Region(name, source)
        code, lo, hi = region.generate()
        blocks.append(code)
        for pc in region.members:
            hooks[pc] = hook(name, pc, lo, hi)
    fns = functions(source)
    for pc in sorted(hooks, key=lambda p: fns[p][0], reverse=True):
        start = fns[pc][0]
        head = source.index("{\n", start) + 2
        source = source[:head] + hooks[pc] + source[head:]
    first = min(fns[pc][0] for pc in hooks)
    anchor = source.rindex("\nvoid ", 0, first + 1) + 1 if source[first:first + 5] != "void " else first
    # Members are defined after the region functions; declare them first.
    decls = "".join(f"void {FN}{pc}(spu_context* ctx);\n" for pc in sorted(fns))
    return source[:anchor] + decls + "\n".join(blocks) + "\n" + source[anchor:]


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("lift", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--regions", default="pack,skin")
    args = parser.parse_args()
    result = patch(args.lift.read_text(encoding="utf-8"), args.regions.split(","))
    with args.output.open("x", encoding="utf-8") as f:
        f.write(result)
