#!/usr/bin/env python3
"""Automatic AVX2 + __m128i self-loop & CRT LS-fill specialization for lifted SPU loops.

1. For pure-compute + LS-access self-IB loops (`bi $rTGT`) and direct-goto inner
   loops (`loc_XXXX: ... goto loc_XXXX;`), generates a bit-exact AVX2 (no-fma,
   double-precision intermediate) C `do { ... } while (...)` helper with:
     - __m128i locals (top-14 written regs or all regs when <=14 total, keeping
       read-only masks in ctx->gpr[] to avoid stack spills)
     - _mm_cvtsi128_si32 word-0 reads (eliminating Clang {i32, i96} SROA splits)
     - cached `uint8_t* const _ls = ctx->ls` direct byte-swapped LS helpers
     - CPUID + XGETBV runtime guard (safe on pre-AVX2 CPUs)
     - GT5P_SPU_SELFLOOP=0 runtime rollback switch
2. Recognizes the exact 4-line CRT .bss LS-fill loop (`loc_00004124`, billions of
   iterations across 01.04 & 02.11 SPU jobs) and replaces it with an exact bulk
   memset/128-bit LS fill helper preserving all 4 lanes of the counter and compare
   registers (works on all SSE4.1+ CPUs, guarded by GT5P_SPU_SELFLOOP!=0).

Run after spu_w6_merge.py in POST_LIFT. generated/ is not in the repo.

    python scripts/spu_selfloop.py            # patch generated/spu_lifted (idempotent)
    python scripts/spu_selfloop.py --check    # dry-run only; do not write
    python scripts/spu_selfloop.py --restore  # undo (requires .selfloop.orig)
    python scripts/spu_selfloop.py <src> <dst> [--pcs 9500,...]
"""
import argparse
import sys
import collections
import re
from pathlib import Path

GEN = Path(__file__).resolve().parent.parent / "generated" / "spu_lifted"
REG = re.compile(r"ctx->gpr\[(\d+)\]")
GPR_U32 = re.compile(r"ctx->gpr\[(\d+)\]\._u32\[0\]")
GPR_PLAIN = re.compile(r"ctx->gpr\[(\d+)\](?!\.)")

FORBIDDEN_OPS = {
    "wrch", "rdch", "rchcnt", "stop", "stopd", "halt", "sync", "dsync",
    "syncc", "arch_fence", "unsupported", "indirect_branch", "drain_call",
    "regpromo_check", "ib_direct_ok",
}

HELPER_PREAMBLE = r"""
/* spu_selfloop begin */
#if defined(SPU_LS_NO_PROBES) && defined(__SSE4_1__)
 #include <immintrin.h>
#ifdef _MSC_VER
 #include <intrin.h>
#endif
 #include <stdio.h>
 #include <stdlib.h>
 #include <string.h>

static inline int spu_sl_fill_enabled(void) {
    static int mode = 0;
    if (!mode) {
        const char* e = getenv("GT5P_SPU_SELFLOOP");
        mode = (e && e[0] == '0' && !e[1]) ? -1 : 1;
    }
    return mode > 0;
}

/* Exact bulk LS fill for the 4-line CRT .bss fill loop:
 *   do { ls_w128(rA + rB, rV); rA = spu_ai(rA, 16); rC = spu_clgt(rE, rA); } while (rC._u32[0] != 0);
 * Returns 1 if handled (updating all 4 lanes of rA and rC identically), 0 to run lifted loop. */
static inline int spu_sl_bulk_fill_clgt(spu_context* ctx, int rA, int rB, int rV, int rC, int rE) {
    if (!spu_sl_fill_enabled()) return 0;
    uint32_t a = ctx->gpr[rA]._u32[0];
    uint32_t b = ctx->gpr[rB]._u32[0];
    uint32_t e = ctx->gpr[rE]._u32[0];
    if (a >= e) return 0;
    uint32_t n = ((e - a - 1u) >> 4) + 1u;
    if (n == 0u || n > 16384u) return 0;
    uint64_t end64 = (uint64_t)a + (uint64_t)n * 16u;
    if (end64 > 0xFFFFFFFFull) return 0;
    uint32_t start = (a + b) & 0x3FFF0u;
    if ((uint64_t)start + (uint64_t)n * 16u > 0x40000ull) return 0;
    uint8_t* dst = ctx->ls + start;
    __m128i val = _mm_loadu_si128((const __m128i*)&ctx->gpr[rV]);
    if (_mm_testz_si128(val, val)) {
        memset(dst, 0, (size_t)n * 16u);
    } else {
        const __m128i bs = _mm_setr_epi8(3,2,1,0, 7,6,5,4, 11,10,9,8, 15,14,13,12);
        __m128i bv = _mm_shuffle_epi8(val, bs);
        for (uint32_t i = 0; i < n; i++) {
            _mm_storeu_si128((__m128i*)(dst + (size_t)i * 16u), bv);
        }
    }
    __m128i curA = _mm_loadu_si128((const __m128i*)&ctx->gpr[rA]);
    __m128i newA = _mm_add_epi32(curA, _mm_set1_epi32((int)(n * 16u)));
    _mm_storeu_si128((__m128i*)&ctx->gpr[rA], newA);
    ctx->gpr[rC] = spu_clgt(ctx->gpr[rE], ctx->gpr[rA]);
    return 1;
}

#if (defined(__clang__) || defined(__GNUC__)) && !defined(__FMA__) && !defined(SPU_FMA_LIBM) && !defined(GT5P_SPU_AUDIO_MATH_H)
#define SPU_SL_HAVE_AVX2 1
#define SPU_SL_AVX __attribute__((target("avx2,no-fma"), always_inline)) static inline
SPU_SL_AVX __m128i spu_sl_i(u128 x) { __m128i v; memcpy(&v, &x, 16); return v; }
SPU_SL_AVX u128 spu_sl_u(__m128i v) { u128 x; memcpy(&x, &v, 16); return x; }
SPU_SL_AVX uint32_t spu_sl_u32(__m128i v) { return (uint32_t)_mm_cvtsi128_si32(v); }
SPU_SL_AVX u128 spu_sl_ls_r128(const uint8_t* ls, uint32_t lsa) {
    const uint8_t* p = ls + (lsa & 0x3FFF0u);
    const __m128i bs = _mm_setr_epi8(3,2,1,0, 7,6,5,4, 11,10,9,8, 15,14,13,12);
    return spu_sl_u(_mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)p), bs));
}
SPU_SL_AVX void spu_sl_ls_w128(uint8_t* ls, uint32_t lsa, u128 val) {
    uint8_t* p = ls + (lsa & 0x3FFF0u);
    const __m128i bs = _mm_setr_epi8(3,2,1,0, 7,6,5,4, 11,10,9,8, 15,14,13,12);
    _mm_storeu_si128((__m128i*)p, _mm_shuffle_epi8(spu_sl_i(val), bs));
}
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
#ifdef _MSC_VER
    int cpu[4];
    __cpuidex(cpu, 1, 0);
    if ((cpu[2] & 0x18000000) != 0x18000000 || (_xgetbv(0) & 6) != 6) return 0;
    __cpuidex(cpu, 7, 0);
    return (cpu[1] & 32) != 0;
#else
    unsigned int eax, ebx, ecx, edx;
    __asm__ __volatile__("cpuid" : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(1), "c"(0));
    if ((ecx & 0x18000000u) != 0x18000000u) return 0;
    unsigned int xlo, xhi;
    __asm__ __volatile__("xgetbv" : "=a"(xlo), "=d"(xhi) : "c"(0));
    if ((xlo & 6u) != 6u) return 0;
    __asm__ __volatile__("cpuid" : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(7), "c"(0));
    return (ebx & 32u) != 0;
#endif
}
static int spu_sl_enabled(void) {
    static int mode = 0;
    if (!mode) {
        const char* e = getenv("GT5P_SPU_SELFLOOP");
        mode = (!(e && e[0] == '0' && !e[1]) && spu_sl_avx2_supported()) ? 1 : -1;
    }
    return mode > 0;
}
#define SPU_SL_ENABLED() spu_sl_enabled()
#else
#define SPU_SL_ENABLED() 0
#endif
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

BULK_FILL_RE = re.compile(
    r"^(loc_([0-9A-F]{8}):)\n"
    r"[ \t]*spu_ls_write128\(ctx,\s*ctx->gpr\[(\d+)\]\._u32\[0\]\s*\+\s*ctx->gpr\[(\d+)\]\._u32\[0\],\s*ctx->gpr\[(\d+)\]\);\n"
    r"[ \t]*ctx->gpr\[\3\]\s*=\s*spu_ai\(ctx->gpr\[\3\],\s*16\);\n"
    r"[ \t]*ctx->gpr\[(\d+)\]\s*=\s*spu_clgt\(ctx->gpr\[(\d+)\],\s*ctx->gpr\[\3\]\);\n"
    r"[ \t]*if \(ctx->gpr\[\6\]\._u32\[0\] != 0\) goto loc_\2;",
    re.M,
)


def find_bulk_fills(source):
    """Find exact 4-line CRT .bss LS-fill loops (e.g. loc_00004124)."""
    found = []
    for m in BULK_FILL_RE.finditer(source):
        pc_hex8 = m.group(2)
        rA, rB, rV, rC, rE = int(m.group(3)), int(m.group(4)), int(m.group(5)), int(m.group(6)), int(m.group(7))
        if rA in (rB, rV, rC, rE) or rC in (rB, rV, rE):
            continue
        # Ensure label has no other goto in enclosing function
        fn_start = max(source.rfind("\nvoid ", 0, m.start()), source.rfind("\nstatic void ", 0, m.start()))
        fn_end = source.find("\n}", m.end())
        if fn_start < 0 or fn_end < 0:
            continue
        fn_text = source[fn_start:fn_end]
        if fn_text.count(f"goto loc_{pc_hex8};") != 1 or "spu_native_patch" in fn_text:
            continue
        found.append({
            "kind": "bulk_fill",
            "pc_hex8": pc_hex8,
            "pc_short": f"{int(pc_hex8, 16):X}",
            "span_start": m.start(),
            "span_end": m.end(),
            "orig_text": m.group(0),
            "rA": rA, "rB": rB, "rV": rV, "rC": rC, "rE": rE,
        })
    return found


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
        if any(tok in body for tok in ("spu_native_patch", "spu_regpromo", "spu_region")):
            continue
        lines = body.splitlines()
        start_idx = 0
        while start_idx < len(lines) and (
            "w4v_enabled" in lines[start_idx] or lines[start_idx].strip() == ""
        ):
            start_idx += 1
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
        ok = True
        reads, writes = set(), set()
        for l in loop_lines:
            s = l.strip()
            if not s or s in ("/* nop */;", "/* branch hint (ignored) */;"):
                continue
            if any(tok in s for tok in ("if (", "goto ", "return", "switch ", "case ", "SPU_RET", "g_spu_trampoline", ":")):
                ok = False
                break
            for nm in re.finditer(r"ctx->gpr\[\d+\]\.([A-Za-z0-9_\[\]]+)", s):
                if nm.group(1) != "_u32[0]":
                    ok = False
                    break
            if not ok:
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
            for r in REG.findall(wm.group(2)):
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


def find_direct_loops(source, min_lines=5):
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
        fn_start = max(source.rfind("\nvoid ", 0, m.start()), source.rfind("\nstatic void ", 0, m.start()))
        fn_end = source.find("\n}", m.end())
        if fn_start < 0 or fn_end < 0:
            continue
        fn_text = source[fn_start:fn_end]
        if (fn_text.count(f"goto loc_{pc_hex8};") != 1 or
                any(tok in fn_text for tok in ("spu_native_patch", "spu_regpromo", "spu_region", "unpack_", "w6_ru(", "w6_au("))):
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
            for nm in re.finditer(r"ctx->gpr\[\d+\]\.([A-Za-z0-9_\[\]]+)", s):
                if nm.group(1) != "_u32[0]":
                    ok = False
                    break
            if not ok:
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
    body_txt = "\n".join(info["loop_lines"])
    counts = collections.Counter(int(x) for x in REG.findall(body_txt))
    counts[info["cond_reg"]] += 2
    all_regs = sorted(set(info["reads"]) | set(info["writes"]))
    writes_set = set(info["writes"])
    # PGTA V2 promotion policy: all regs if <=14 total, else top-14 written regs
    if len(all_regs) <= 14:
        promo = all_regs
    else:
        promo = sorted(sorted(writes_set, key=lambda r: (-counts[r], r))[:14])
    pset = set(promo)
    pwrites = sorted(r for r in promo if r in writes_set)
    uses_ls = ("spu_ls_read128(" in body_txt) or ("spu_ls_write128(" in body_txt)

    out = [
        "#if defined(SPU_LS_NO_PROBES) && defined(__SSE4_1__) && defined(SPU_SL_HAVE_AVX2)",
        '__attribute__((target("avx2,no-fma"), noinline))',
        f"static void spu_sl_loop_{pc}(spu_context* __restrict ctx) {{",
    ]
    if uses_ls:
        out.append("    uint8_t* const _ls = ctx->ls;")
    for r in promo:
        if r in info["reads"]:
            out.append(f"    __m128i r{r} = _mm_loadu_si128((const __m128i*)&ctx->gpr[{r}]);")
        else:
            out.append(f"    __m128i r{r} = _mm_setzero_si128();")
    if kind == "self_ib":
        out.append("    uint32_t iters = 0;")
    out.append("    do {")
    for l in info["loop_lines"]:
        m_asn = re.match(r"^(\s*)ctx->gpr\[(\d+)\]\s*=\s*(.+?);(\s*)$", l)
        if m_asn and int(m_asn.group(2)) in pset:
            ind, rn, rhs, tail = m_asn.group(1), int(m_asn.group(2)), m_asn.group(3), m_asn.group(4)
            rhs = GPR_U32.sub(lambda mm: f"spu_sl_u32(r{mm.group(1)})" if int(mm.group(1)) in pset else mm.group(0), rhs)
            rhs = GPR_PLAIN.sub(lambda mm: f"spu_sl_u(r{mm.group(1)})" if int(mm.group(1)) in pset else mm.group(0), rhs)
            nl = f"{ind}r{rn} = spu_sl_i({rhs});{tail}"
        else:
            nl = GPR_U32.sub(lambda mm: f"spu_sl_u32(r{mm.group(1)})" if int(mm.group(1)) in pset else mm.group(0), l)
            nl = GPR_PLAIN.sub(lambda mm: f"spu_sl_u(r{mm.group(1)})" if int(mm.group(1)) in pset else mm.group(0), nl)
        if uses_ls:
            nl = nl.replace("spu_ls_read128(ctx, ", "spu_sl_ls_r128(_ls, ")
            nl = nl.replace("spu_ls_write128(ctx, ", "spu_sl_ls_w128(_ls, ")
        for old, new in SUBST:
            nl = nl.replace(old, new)
        out.append("    " + nl)
    if kind == "self_ib":
        out.append("        iters++;")
    cr = info["cond_reg"]
    cond_expr = f"spu_sl_u32(r{cr})" if cr in pset else f"ctx->gpr[{cr}]._u32[0]"
    out.append(f"    }} while ({cond_expr} {info['cond_op']} 0);")
    if kind == "self_ib":
        out.append("    ctx->steps += iters;")
    for r in pwrites:
        out.append(f"    _mm_storeu_si128((__m128i*)&ctx->gpr[{r}], r{r});")
    out.append("}")
    out.append("#endif")
    return "\n".join(out)


def patch_source(source, only_pcs=None, include_direct=True):
    if "/* spu_selfloop begin */" in source:
        return source, []
    fill_infos = find_bulk_fills(source) if only_pcs is None else []
    ib_infos = find_selfloops(source, only_pcs=only_pcs)
    dir_infos = find_direct_loops(source) if (include_direct and only_pcs is None) else []

    seen_pcs = set()
    edits = []
    for i in fill_infos:
        if i["pc_short"] not in seen_pcs:
            seen_pcs.add(i["pc_short"])
            edits.append((i["span_start"], i["span_end"], i))
    for i in ib_infos:
        if i["pc_short"] not in seen_pcs:
            if any(s <= i["fn_start"] < e or i["fn_start"] <= s < i["fn_end"] for s, e, _ in edits):
                continue
            seen_pcs.add(i["pc_short"])
            edits.append((i["fn_start"], i["fn_end"], i))
    for i in dir_infos:
        if i["pc_short"] not in seen_pcs:
            if any(s <= i["span_start"] < e or i["span_start"] <= s < i["span_end"] for s, e, _ in edits):
                continue
            seen_pcs.add(i["pc_short"])
            edits.append((i["span_start"], i["span_end"], i))
    if not edits:
        return source, []

    edits.sort(key=lambda x: x[0], reverse=True)
    helpers = [HELPER_PREAMBLE] + [
        emit_helper(i) for _, _, i in reversed(edits) if i["kind"] != "bulk_fill"
    ]
    out = source
    for s, e, info in edits:
        pc = info["pc_short"]
        if info["kind"] == "bulk_fill":
            new_text = (
                f"#if defined(SPU_LS_NO_PROBES) && defined(__SSE4_1__)\n"
                f"        if (!spu_sl_bulk_fill_clgt(ctx, {info['rA']}, {info['rB']}, {info['rV']}, {info['rC']}, {info['rE']}))\n"
                f"#endif\n"
                f"        {{\n{info['orig_text']}\n        }}"
            )
        elif info["kind"] == "self_ib":
            lines = list(info["lines"])
            lines.insert(info["ib_idx"] + 1, f"loc_sl_after_{pc}:; /* spu_selfloop */")
            guard = (
                f"#if defined(SPU_LS_NO_PROBES) && defined(__SSE4_1__) && defined(SPU_SL_HAVE_AVX2)\n"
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
                f"#if defined(SPU_LS_NO_PROBES) && defined(__SSE4_1__) && defined(SPU_SL_HAVE_AVX2)\n"
                f"        if (SPU_SL_ENABLED()) {{ spu_sl_loop_{pc}(ctx); }} else\n"
                f"#endif\n"
                f"        {{\n{info['label_line']}\n{info['body']}\n{info['cond_line']}\n        }}"
            )
        out = out[:s] + new_text + out[e:]

    first_fn = re.search(r"^(?:static )?void [A-Za-z0-9_]+_(?:spu_func_|w6reg_)", out, re.M)
    if not first_fn:
        raise ValueError("no spu_func or w6reg found")
    # Also avoid inserting inside an #if block right before a w6reg_avx2
    pos = first_fn.start()
    prev_nl = out.rfind("\n", 0, pos)
    prev_line = out[out.rfind("\n", 0, prev_nl) + 1:prev_nl] if prev_nl > 0 else ""
    if "__attribute__" in prev_line:
        pos = out.rfind("\n", 0, prev_nl) + 1
        prev_nl2 = out.rfind("\n", 0, pos - 1)
        prev_line2 = out[prev_nl2 + 1:pos - 1] if prev_nl2 >= 0 else ""
        if prev_line2.startswith("#if"):
            pos = prev_nl2 + 1
    out = out[:pos] + "\n".join(helpers) + "\n\n" + out[pos:]
    return out, [i for _, _, i in reversed(edits)]


def patch_dir(root: Path, mode: str, only=None):
    total_files = total_loops = total_fills = 0
    for p in sorted(root.glob("*/spu_recomp.c")):
        orig = p.with_suffix(".c.selfloop.orig")
        if mode == "--restore":
            if orig.is_file():
                p.write_text(orig.read_text(encoding="utf-8"), encoding="utf-8", newline="")
                orig.unlink()
                print(f"  {p.parent.name:16s}: restored")
            continue
        text = p.read_text(encoding="utf-8", errors="replace")
        if "/* spu_selfloop begin */" in text:
            if mode == "--check":
                print(f"  {p.parent.name:16s}: already patched")
            continue
        patched, infos = patch_source(text, only_pcs=only)
        if infos:
            total_files += 1
            n_fill = sum(1 for i in infos if i["kind"] == "bulk_fill")
            total_loops += len(infos) - n_fill
            total_fills += n_fill
            if mode == "--check":
                print(f"  {p.parent.name:16s}: needs patching ({len(infos) - n_fill} loops, {n_fill} bulk-fills)")
            else:
                orig.write_text(text, encoding="utf-8", newline="")
                p.write_text(patched, encoding="utf-8", newline="")
                print(f"  {p.parent.name:16s}: {len(infos) - n_fill:2d} loops, {n_fill:2d} bulk-fills")
    if mode != "--restore":
        print(f"Total: {total_loops} loops + {total_fills} bulk-fills across {total_files} SPU images "
              f"({'check only' if mode == '--check' else 'patched'})")
    return 1 if mode == "--check" and total_files else 0   # files that still need it


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("src", type=Path, nargs="?")
    ap.add_argument("dst", type=Path, nargs="?")
    ap.add_argument("--all-dir", type=Path, help="patch every */spu_recomp.c in-place under this directory")
    ap.add_argument("--check", action="store_true", help="dry-run only; do not write")
    ap.add_argument("--restore", action="store_true", help="restore .selfloop.orig backups")
    ap.add_argument("--pcs", help="comma-separated hex PCs to patch (default: all eligible)")
    args = ap.parse_args()
    only = set(p.strip().upper().lstrip("0X") for p in args.pcs.split(",")) if args.pcs else None
    mode = "--restore" if args.restore else ("--check" if args.check else "")
    if args.all_dir:
        return patch_dir(args.all_dir, mode, only)
    if not args.src:
        if GEN.is_dir():
            return patch_dir(GEN, mode, only)
        return 0
    text = args.src.read_text(encoding="utf-8", errors="replace")
    patched, infos = patch_source(text, only_pcs=only)
    print(f"Found {len(infos)} eligible loops/fills:")
    for i in infos:
        if i["kind"] == "bulk_fill":
            print(f"  0x{i['pc_short']:>5s} [bulk_fill] rA={i['rA']} rB={i['rB']} rV={i['rV']} rC={i['rC']} rE={i['rE']}")
        else:
            tgt = f"tgt=r{i['tgt_reg']}" if "tgt_reg" in i else "direct"
            print(f"  0x{i['pc_short']:>5s} [{i['kind']:7s}] lines={len(i['loop_lines']):3d} reads={len(i['reads']):2d} writes={len(i['writes']):2d} cond=r{i['cond_reg']}{i['cond_op']}0 {tgt}")
    if args.dst and not args.check:
        args.dst.write_text(patched, encoding="utf-8", newline="")
        print(f"Wrote {args.dst}")


if __name__ == "__main__":
    sys.exit(main())
