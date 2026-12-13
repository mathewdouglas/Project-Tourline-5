#!/usr/bin/env python3
"""Automatic AVX2 self-loop specialization for lifted SPU indirect-branch loops.

Many hot SPU inner loops (e.g. GT5 W4 b0196FF40 0x9500, 0x9300, 0x9138, 0xA6B8,
0xBB18, 0xBD98, 0xC038, 0xC5E0) branch back to themselves via an indirect branch
(`bi $rTGT`), which forces the baseline lifter to spill/reload 30-50 128-bit
registers to ctx->gpr[] and run spu_ib_direct_ok() + switch + musttail on every
single iteration.

For any pure-compute + LS-access self-IB loop whose target register is invariant
across the loop, this pass generates a bit-exact AVX2 (no-fma, double-precision
intermediate) C `do { ... } while (...)` helper guarded by:
  - GT5P_SPU_SELFLOOP != 0 (runtime kill switch, default on when patched, =0 rollback)
  - CPUID AVX2 + OS XSAVE support
  - !ctx->int_enable && (ctx->gpr[TGT]._u32[0] & 0x3FFFCu) == PC
  - spu_ib_direct_ok(ctx, PC, PC) checked once on entry

Usage:
    python scripts/spu_selfloop.py <in_spu_recomp.c> <out_spu_recomp.c> [--pcs 9500,9300,...]
"""
import argparse
import re
from pathlib import Path

REG = re.compile(r"ctx->gpr\[(\d+)\]")
FORBIDDEN_OPS = {
    "wrch", "rdch", "rchcnt", "stop", "stopd", "halt", "sync", "dsync",
    "syncc", "arch_fence", "unsupported", "indirect_branch", "drain_call",
    "regpromo_check", "ib_direct_ok",
}

HELPER_PREAMBLE = r"""
/* spu_selfloop begin */
#if defined(SPU_LS_NO_PROBES) && !defined(__FMA__) && !defined(SPU_FMA_LIBM)
#include <immintrin.h>
#include <intrin.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SPU_SL_AVX __attribute__((target("avx2,no-fma"), always_inline)) static inline
SPU_SL_AVX __m128i spu_sl_i(u128 x) { __m128i v; memcpy(&v, &x, 16); return v; }
SPU_SL_AVX u128 spu_sl_u(__m128i v) { u128 x; memcpy(&x, &v, 16); return x; }
SPU_SL_AVX __m256d spu_sl_d(__m128i v) { return _mm256_cvtps_pd(_mm_castsi128_ps(v)); }
SPU_SL_AVX u128 spu_sl_round(__m256d v) { return spu_sl_u(_mm_castps_si128(_mm256_cvtpd_ps(v))); }
SPU_SL_AVX u128 spu_sl_fma(u128 a, u128 b, u128 c) {
    return spu_sl_round(_mm256_add_pd(_mm256_mul_pd(spu_sl_d(spu_sl_i(a)), spu_sl_d(spu_sl_i(b))), spu_sl_d(spu_sl_i(c))));
}
SPU_SL_AVX u128 spu_sl_fms(u128 a, u128 b, u128 c) {
    return spu_sl_round(_mm256_sub_pd(_mm256_mul_pd(spu_sl_d(spu_sl_i(a)), spu_sl_d(spu_sl_i(b))), spu_sl_d(spu_sl_i(c))));
}
SPU_SL_AVX u128 spu_sl_fnms(u128 a, u128 b, u128 c) {
    return spu_sl_round(_mm256_sub_pd(spu_sl_d(spu_sl_i(c)), _mm256_mul_pd(spu_sl_d(spu_sl_i(a)), spu_sl_d(spu_sl_i(b)))));
}
SPU_SL_AVX u128 spu_sl_shufb(u128 a, u128 b, u128 c) {
    __m128i ctl = spu_sl_i(c), index = _mm_xor_si128(ctl, _mm_set1_epi8(3));
    __m128i sel = _mm_and_si128(_mm_slli_epi16(ctl, 3), _mm_set1_epi8(-128));
    __m128i left = _mm_shuffle_epi8(spu_sl_i(a), _mm_or_si128(index, sel));
    __m128i right = _mm_shuffle_epi8(spu_sl_i(b), _mm_or_si128(index, _mm_xor_si128(sel, _mm_set1_epi8(-128))));
    __m128i spec = _mm_setr_epi8(0,0,0,0, 0,0,0,0, 0,0,0,0, -1,-1,-128,-128);
    __m128i hi = _mm_and_si128(_mm_srli_epi16(ctl, 4), _mm_set1_epi8(15));
    return spu_sl_u(_mm_or_si128(_mm_or_si128(left, right), _mm_shuffle_epi8(spec, hi)));
}
SPU_SL_AVX u128 spu_sl_shl(u128 a, u128 b) {
    return spu_sl_u(_mm_sllv_epi32(spu_sl_i(a), _mm_and_si128(spu_sl_i(b), _mm_set1_epi32(63))));
}
SPU_SL_AVX u128 spu_sl_rot(u128 a, u128 b) {
    __m128i A = spu_sl_i(a), l = _mm_and_si128(spu_sl_i(b), _mm_set1_epi32(31));
    return spu_sl_u(_mm_or_si128(_mm_sllv_epi32(A, l), _mm_srlv_epi32(A, _mm_sub_epi32(_mm_set1_epi32(32), l))));
}
SPU_SL_AVX u128 spu_sl_rotm(u128 a, u128 b) {
    __m128i sh = _mm_and_si128(_mm_sub_epi32(_mm_setzero_si128(), spu_sl_i(b)), _mm_set1_epi32(63));
    return spu_sl_u(_mm_srlv_epi32(spu_sl_i(a), sh));
}
SPU_SL_AVX u128 spu_sl_rotma(u128 a, u128 b) {
    __m128i sh = _mm_and_si128(_mm_sub_epi32(_mm_setzero_si128(), spu_sl_i(b)), _mm_set1_epi32(63));
    return spu_sl_u(_mm_srav_epi32(spu_sl_i(a), sh));
}
#undef SPU_SL_AVX

__attribute__((target("xsave"), noinline))
static int spu_sl_avx2_supported(void) {
    int cpu[4];
    __cpuidex(cpu, 1, 0);
    if ((cpu[2] & 0x18000000) != 0x18000000 || (_xgetbv(0) & 6) != 6) return 0;
    __cpuidex(cpu, 7, 0);
    return (cpu[1] & 32) != 0;
}
static int spu_sl_enabled(void) {
    static __declspec(thread) int mode;
    if (!mode) {
        const char* e = getenv("GT5P_SPU_SELFLOOP");
        mode = (!(e && e[0] == '0') && spu_sl_avx2_supported()) ? 1 : -1;
        if (mode > 0) {
            static int logged;
            if (!logged) { logged = 1; fprintf(stderr, "[spu-selfloop] enabled (AVX2)\n"); }
        }
    }
    return mode > 0;
}
#define SPU_SL_ENABLED() spu_sl_enabled()
#else
#define SPU_SL_ENABLED() 0
#endif
/* spu_selfloop end */
"""

SUBST = (
    ("spu_fma(", "spu_sl_fma("),
    ("spu_fms(", "spu_sl_fms("),
    ("spu_fnms(", "spu_sl_fnms("),
    ("spu_shufb(", "spu_sl_shufb("),
    ("spu_shl(", "spu_sl_shl("),
    ("spu_rot(", "spu_sl_rot("),
    ("spu_rotm(", "spu_sl_rotm("),
    ("spu_rotma(", "spu_sl_rotma("),
)


def find_selfloops(source, only_pcs=None):
    """Find pure-compute self-IB loops in lifted SPU source."""
    found = []
    fn_re = re.compile(r"^void ([A-Za-z0-9_]+_spu_func_([0-9A-F]{8}))\(spu_context\* ctx\) \{\n(.*?)\n\}", re.M | re.S)
    for m in fn_re.finditer(source):
        fn_name, pc_hex8, body = m.group(1), m.group(2), m.group(3)
        pc_int = int(pc_hex8, 16)
        pc_short = f"{pc_int:X}"
        if only_pcs is not None and pc_short not in only_pcs and pc_hex8 not in only_pcs:
            continue
        lines = body.splitlines()
        # Skip leading regpromo / native_patch wrapper lines if present
        start_idx = 0
        while start_idx < len(lines) and (
            "spu_regpromo" in lines[start_idx]
            or "spu_region" in lines[start_idx]
            or "spu_native_patch" in lines[start_idx]
            or "w4v_enabled" in lines[start_idx]
            or lines[start_idx].strip() == ""
        ):
            start_idx += 1
        # Find first conditional self-IB exit
        ib_idx = -1
        cond_reg = cond_op = tgt_reg = None
        for i in range(start_idx, len(lines)):
            l = lines[i]
            if f"case 0x{pc_short}u:" in l:
                cm = re.match(
                    r"^\s*if \(ctx->gpr\[(\d+)\]\._u32\[0\] (!=|==) 0\) \{ \{ const uint32_t _ibt = ctx->gpr\[(\d+)\]\._u32\[0\] & 0x3FFFCu;",
                    l,
                )
                if cm:
                    ib_idx = i
                    cond_reg, cond_op, tgt_reg = int(cm.group(1)), cm.group(2), int(cm.group(3))
                break
        if ib_idx <= start_idx:
            continue
        loop_lines = lines[start_idx:ib_idx]
        # Verify every line in loop_lines is pure compute / LS access (no branches, labels, calls)
        ok = True
        reads, writes = set(), set()
        for l in loop_lines:
            s = l.strip()
            if not s or s in ("/* nop */;", "/* branch hint (ignored) */;"):
                continue
            if any(tok in s for tok in ("if (", "goto ", "return", "switch ", "case ", "SPU_RET", "g_spu_trampoline", ":")):
                ok = False
                break
            ops = re.findall(r"spu_([a-zA-Z0-9_]+)\(", s)
            if not ops or any(op in FORBIDDEN_OPS for op in ops):
                ok = False
                break
            wm = re.match(r"^(?:ctx->gpr\[(\d+)\]\s*=\s*)?spu_[a-zA-Z0-9_]+\((.*)\);$", s)
            if not wm:
                ok = False
                break
            wreg = int(wm.group(1)) if wm.group(1) else None
            args_str = wm.group(2)
            for r in REG.findall(args_str):
                ri = int(r)
                if ri not in writes:
                    reads.add(ri)
            if wreg is not None:
                writes.add(wreg)
        if not ok or tgt_reg in writes:
            continue
        reads.add(cond_reg)
        found.append({
            "kind": "self_ib",
            "fn_name": fn_name,
            "pc_hex8": pc_hex8,
            "pc_short": pc_short,
            "pc_int": pc_int,
            "fn_start": m.start(),
            "fn_end": m.end(),
            "start_idx": start_idx,
            "ib_idx": ib_idx,
            "lines": lines,
            "loop_lines": loop_lines,
            "reads": sorted(reads),
            "writes": sorted(writes),
            "cond_reg": cond_reg,
            "cond_op": cond_op,
            "tgt_reg": tgt_reg,
        })
    return found


def find_direct_loops(source, min_lines=8):
    """Find pure-compute direct-goto inner loops (`loc_XXXX: ... if (cond) goto loc_XXXX;`)."""
    found = []
    loop_re = re.compile(
        r"^(loc_([0-9A-F]{8}):)\n(.*?)\n([ \t]*if \(ctx->gpr\[(\d+)\]\._u32\[0\] (!=|==) 0\) goto loc_\2;)",
        re.M | re.S,
    )
    for m in loop_re.finditer(source):
        label_line, pc_hex8, body, cond_line, cond_r, cond_op = (
            m.group(1), m.group(2), m.group(3), m.group(4), int(m.group(5)), m.group(6)
        )
        pc_int = int(pc_hex8, 16)
        pc_short = f"{pc_int:X}"
        # Ensure label is only jumped to by this single back-edge inside its function
        fn_start = source.rfind("\nvoid ", 0, m.start())
        fn_end = source.find("\n}", m.end())
        if fn_start < 0 or fn_end < 0:
            continue
        fn_text = source[fn_start:fn_end]
        if fn_text.count(f"goto loc_{pc_hex8};") != 1 or "spu_native_patch" in body or "unpack_" in fn_text:
            continue
        loop_lines = body.splitlines()
        ok = True
        reads, writes = set(), set()
        n_insns = 0
        for l in loop_lines:
            s = l.strip()
            if not s or s in ("/* nop */;", "/* branch hint (ignored) */;"):
                continue
            if any(tok in s for tok in ("if (", "goto ", "return", "switch ", "case ", "SPU_RET", "g_spu_trampoline", ":")):
                ok = False
                break
            ops = re.findall(r"spu_([a-zA-Z0-9_]+)\(", s)
            if not ops or any(op in FORBIDDEN_OPS for op in ops):
                ok = False
                break
            wm = re.match(r"^(?:ctx->gpr\[(\d+)\]\s*=\s*)?spu_[a-zA-Z0-9_]+\((.*)\);$", s)
            if not wm:
                ok = False
                break
            n_insns += 1
            wreg = int(wm.group(1)) if wm.group(1) else None
            for r in REG.findall(wm.group(2)):
                ri = int(r)
                if ri not in writes:
                    reads.add(ri)
            if wreg is not None:
                writes.add(wreg)
        if not ok or n_insns < min_lines:
            continue
        reads.add(cond_r)
        found.append({
            "kind": "direct",
            "pc_hex8": pc_hex8,
            "pc_short": pc_short,
            "pc_int": pc_int,
            "span_start": m.start(),
            "span_end": m.end(),
            "label_line": label_line,
            "body": body,
            "cond_line": cond_line,
            "loop_lines": loop_lines,
            "reads": sorted(reads),
            "writes": sorted(writes),
            "cond_reg": cond_r,
            "cond_op": cond_op,
        })
    return found


def emit_helper(info):
    pc = info["pc_short"]
    kind = info.get("kind", "self_ib")
    all_regs = sorted(set(info["reads"]) | set(info["writes"]))
    out = [
        "#if defined(SPU_LS_NO_PROBES) && !defined(__FMA__) && !defined(SPU_FMA_LIBM)",
        '__attribute__((target("avx2,no-fma"), noinline))',
        f"static void spu_sl_loop_{pc}(spu_context* ctx) {{",
    ]
    for r in all_regs:
        if r in info["reads"]:
            out.append(f"    u128 r{r} = ctx->gpr[{r}];")
        else:
            out.append(f"    u128 r{r};")
    if kind == "self_ib":
        out.append("    uint32_t iters = 0;")
    out.append("    do {")
    for l in info["loop_lines"]:
        nl = REG.sub(r"r\1", l)
        for old, new in SUBST:
            nl = nl.replace(old, new)
        out.append("    " + nl)
    if kind == "self_ib":
        out.append("        iters++;")
    out.append(f"    }} while (r{info['cond_reg']}._u32[0] {info['cond_op']} 0);")
    if kind == "self_ib":
        out.append("    ctx->steps += iters;")
    for r in info["writes"]:
        out.append(f"    ctx->gpr[{r}] = r{r};")
    out.append("}")
    out.append("#endif")
    return "\n".join(out)


def patch_source(source, only_pcs=None, include_direct=True):
    if "/* spu_selfloop begin */" in source:
        raise ValueError("already patched with spu_selfloop")
    ib_infos = find_selfloops(source, only_pcs=only_pcs)
    dir_infos = find_direct_loops(source) if (include_direct and only_pcs is None) else []
    # Deduplicate by PC and sort all edits by source offset descending so spans never collide
    seen_pcs = set()
    edits = []
    for i in ib_infos:
        if i["pc_short"] not in seen_pcs:
            seen_pcs.add(i["pc_short"])
            edits.append((i["fn_start"], i["fn_end"], i))
    for i in dir_infos:
        if i["pc_short"] not in seen_pcs:
            # Skip if inside an already-patched self_ib function span
            if any(s <= i["span_start"] < e for s, e, _ in edits):
                continue
            seen_pcs.add(i["pc_short"])
            edits.append((i["span_start"], i["span_end"], i))
    if not edits:
        return source, []

    edits.sort(key=lambda x: x[0], reverse=True)
    helpers = [HELPER_PREAMBLE] + [emit_helper(i) for _, _, i in reversed(edits)]
    out = source
    for s, e, info in edits:
        pc = info["pc_short"]
        if info["kind"] == "self_ib":
            lines = list(info["lines"])
            lines.insert(info["ib_idx"] + 1, f"loc_sl_after_{pc}:; /* spu_selfloop */")
            guard = (
                f"#if defined(SPU_LS_NO_PROBES) && !defined(__FMA__) && !defined(SPU_FMA_LIBM)\n"
                f"        if (SPU_SL_ENABLED() && !ctx->int_enable && "
                f"(ctx->gpr[{info['tgt_reg']}]._u32[0] & 0x3FFFCu) == 0x{pc}u && "
                f"spu_ib_direct_ok(ctx, 0x{pc}u, 0x{pc}u)) {{ "
                f"spu_sl_loop_{pc}(ctx); goto loc_sl_after_{pc}; }}\n"
                f"#endif"
            )
            lines.insert(0, guard)
            new_text = f"void {info['fn_name']}(spu_context* ctx) {{\n" + "\n".join(lines) + "\n}"
        else:
            new_text = (
                f"#if defined(SPU_LS_NO_PROBES) && !defined(__FMA__) && !defined(SPU_FMA_LIBM)\n"
                f"        if (SPU_SL_ENABLED()) {{ spu_sl_loop_{pc}(ctx); }} else\n"
                f"#endif\n"
                f"        {{\n{info['label_line']}\n{info['body']}\n{info['cond_line']}\n        }}"
            )
        out = out[:s] + new_text + out[e:]

    first_fn = re.search(r"^(?:static )?void [A-Za-z0-9_]+_spu_func_", out, re.M)
    if not first_fn:
        raise ValueError("no spu_func found")
    out = out[:first_fn.start()] + "\n".join(helpers) + "\n\n" + out[first_fn.start():]
    return out, [i for _, _, i in reversed(edits)]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("src", type=Path, nargs="?")
    ap.add_argument("dst", type=Path, nargs="?")
    ap.add_argument("--all-dir", type=Path, help="patch every */spu_recomp.c in-place under this directory")
    ap.add_argument("--check", action="store_true", help="dry-run only; do not write")
    ap.add_argument("--pcs", help="comma-separated hex PCs to patch (default: all eligible)")
    args = ap.parse_args()
    only = set(p.strip().upper().lstrip("0X") for p in args.pcs.split(",")) if args.pcs else None
    if args.all_dir:
        total_files = total_loops = 0
        for p in sorted(args.all_dir.glob("*/spu_recomp.c")):
            text = p.read_text()
            if "/* spu_selfloop begin */" in text:
                continue
            patched, infos = patch_source(text, only_pcs=only)
            if infos:
                total_files += 1
                total_loops += len(infos)
                if not args.check:
                    p.write_text(patched)
                print(f"  {p.parent.name:16s}: {len(infos):2d} loops")
        print(f"Total: {total_loops} loops across {total_files} SPU images ({'check only' if args.check else 'patched'})")
        return
    if not args.src:
        ap.error("provide src or --all-dir")
    text = args.src.read_text()
    patched, infos = patch_source(text, only_pcs=only)
    print(f"Found {len(infos)} eligible loops:")
    for i in infos:
        tgt = f"tgt=r{i['tgt_reg']}" if "tgt_reg" in i else "direct"
        print(f"  0x{i['pc_short']:>5s} [{i['kind']:7s}] lines={len(i['loop_lines']):3d} reads={len(i['reads']):2d} writes={len(i['writes']):2d} cond=r{i['cond_reg']}{i['cond_op']}0 {tgt}")
    if args.dst and not args.check:
        args.dst.write_text(patched)
        print(f"Wrote {args.dst}")


if __name__ == "__main__":
    main()
