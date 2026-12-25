#!/usr/bin/env python3
"""Basic-block region merger + __m128i loop register promoter for hot lifted SPU images.

1. Merges short-distance musttail edges (A -> B) in hot SPU images (01.04 and 02.11
   W6 scene bodies + top PGO multi-block jobs) into intra-function `goto BB_XXXX;`
   inside tight <=16-block static regions, eliminating musttail jump boundaries and
   dead ctx->pc stores.
2. For pure multi-chunk loop regions (has a back-edge, zero channel/DMA/drain/stop/
   halt/IB/non-tail-call side effects, SPU_LS_NO_PROBES), promotes hot registers to
   __m128i locals (all regs when <=14 total, else top-14 written regs so read-only
   constants stay in ctx->gpr[] without stack-spill bloat), uses _mm_cvtsi128_si32
   for word-0 reads (preventing Clang {i32, i96} SROA splits), caches ctx->ls, and
   emits a CPUID+XGETBV-guarded AVX2 (no-fma, bit-exact double-intermediate FMA)
   twin when the region uses FMA/shufb/variable-shift ops (GT5P_SPU_W6_AVX2=0
   disables the AVX2 twin; GT5P_SPU_W6_PROMO=0 disables promotion).

Run after spu_ib_direct.py. generated/ is not in the repo.

    python scripts/spu_w6_merge.py            # patch (idempotent)
    python scripts/spu_w6_merge.py --check    # report, change nothing
    python scripts/spu_w6_merge.py --restore  # undo (requires .w6merge.orig)
"""
import collections
import re
import sys
from pathlib import Path

GEN = Path(__file__).resolve().parent.parent / "generated" / "spu_lifted"
# Top PGO multi-block SPU images across 01.04 and 02.11 (missing dirs are skipped).
TARGETS = (
    # 01.04
    "b0173BF00",  # W6 scene
    "b01788E00",  # W5/decomp (2.95B PGO)
    "b016D2700",  # 895M PGO
    "b0165A700",  # 920M PGO
    "b0167A280",  # 653M PGO
    # 02.11
    "b01599C80",  # W6 scene
    "j18DE3719",  # 5.90B PGO (05A0->05B0 FMA loop)
    "b015F6780",  # 5.83B PGO
    "b015EFA00",  # 2.43B PGO
    "b017B6500",  # 1.28B PGO
    # Shared (01.04 & 02.11)
    "jFE031AF6",  # 1.88B/2.18B PGO
)
# Later additions. These keep the unmerged blocks next to the merged ones, and GT5P_SPU_MERGE chooses (1; 0 as
# before; 3 follows a GT5P_AB test). Tested by scripts/test/spu_merge_fuzz.py.
TARGETS_SWITCHED = (
    # 01.04
    "b0177D900", "b01697100", "b01968CC0", "b01764200", "b01769000", "b01783080", "b016AD700",
    "b01673D80", "b01765480", "b016E1B00", "b01711A80",
    # 02.11: the programs with the same blocks (three more than above: 01.04 has those in TARGETS)
    "b015E4480", "b014FBC00", "b015C3980", "b015C8780", "b015E9D80", "b01512080", "b014D6D00", "b015C4C00",
    "b01547B80", "b0156EB80", "b01538880", "b014BD280", "b014DD280",
    # Shared (01.04 & 02.11)
    "jD58063CD", "jEB79FDFC", "jF523F26F", "j5DA19516",
)
MARK = "/* spu_w6_merge */"
FN_RE = re.compile(r"^void (gt5p_([A-Za-z0-9_]+)_spu_func_([0-9A-Fa-f]{8}))\(spu_context\* ctx\) \{\s*$")
GPR_REF = re.compile(r"ctx->gpr\[(\d+)\]")
GPR_WRITE = re.compile(r"ctx->gpr\[(\d+)\]\s*=")
GPR_U32 = re.compile(r"ctx->gpr\[(\d+)\]\._u32\[0\]")
GPR_PLAIN = re.compile(r"ctx->gpr\[(\d+)\](?!\.)")

FORBIDDEN_PROMO = (
    "spu_rdch", "spu_wrch", "spu_rchcnt", "spu_stop", "spu_halt",
    "spu_indirect_branch", "spu_ib_direct_ok", "spu_native_patch",
    "spu_regpromo", "spu_region", "spu_selfloop", "&ctx->gpr",
)

DRAIN_CALL_RE = re.compile(
    r"\{\s*int32_t _si = \(int32_t\)ctx->image_id;\s*ctx->host_depth\+\+;\s*"
    r"[A-Za-z0-9_]+\(ctx\);\s*spu_drain_call\(ctx,\s*0x[0-9A-Fa-f]+\);\s*"
    r"ctx->host_depth--;\s*spu_img_restore\(ctx,\s*_si\);\s*\}"
)

AVX2_SUBST = (
    ("spu_fma(", "w6_avx_fma("),
    ("spu_fms(", "w6_avx_fms("),
    ("spu_fnms(", "w6_avx_fnms("),
    ("spu_shufb(", "w6_avx_shufb("),
    ("spu_shl(", "w6_avx_shl("),
    ("spu_rot(", "w6_avx_rot("),
    ("spu_rotm(", "w6_avx_rotm("),
    ("spu_rotma(", "w6_avx_rotma("),
)

PROMO_PREAMBLE = r"""
/* spu_w6_merge promo helpers */
#if defined(SPU_LS_NO_PROBES) && defined(__SSE4_1__)
 #include <immintrin.h>
#ifdef _MSC_VER
 #include <intrin.h>
#endif
static inline u128 w6_ru(__m128i v) { u128 r; memcpy(&r, &v, 16); return r; }
static inline __m128i w6_rx(u128 v) { __m128i r; memcpy(&r, &v, 16); return r; }
static inline uint32_t w6_u32(__m128i v) { return (uint32_t)_mm_cvtsi128_si32(v); }
static inline u128 w6_ls_r128(const uint8_t* ls, uint32_t lsa) {
    const uint8_t* p = ls + (lsa & 0x3FFF0u);
    const __m128i bs = _mm_setr_epi8(3,2,1,0, 7,6,5,4, 11,10,9,8, 15,14,13,12);
    __m128i v = _mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)p), bs);
    u128 r; memcpy(&r, &v, 16); return r;
}
static inline void w6_ls_w128(uint8_t* ls, uint32_t lsa, u128 val) {
    uint8_t* p = ls + (lsa & 0x3FFF0u);
    const __m128i bs = _mm_setr_epi8(3,2,1,0, 7,6,5,4, 11,10,9,8, 15,14,13,12);
    __m128i v; memcpy(&v, &val, 16);
    _mm_storeu_si128((__m128i*)p, _mm_shuffle_epi8(v, bs));
}
#if (defined(__clang__) || defined(__GNUC__)) && !defined(__FMA__) && !defined(SPU_FMA_LIBM) && !defined(GT5P_SPU_AUDIO_MATH_H)
#define W6_HAVE_AVX2 1
#define W6_AVX __attribute__((target("avx2,no-fma"), always_inline)) static inline
W6_AVX __m128i w6_ai(u128 x) { __m128i v; memcpy(&v, &x, 16); return v; }
W6_AVX u128 w6_au(__m128i v) { u128 x; memcpy(&x, &v, 16); return x; }
W6_AVX uint32_t w6_au32(__m128i v) { return (uint32_t)_mm_cvtsi128_si32(v); }
W6_AVX u128 w6_avx_ls_r128(const uint8_t* ls, uint32_t lsa) {
    const uint8_t* p = ls + (lsa & 0x3FFF0u);
    const __m128i bs = _mm_setr_epi8(3,2,1,0, 7,6,5,4, 11,10,9,8, 15,14,13,12);
    return w6_au(_mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)p), bs));
}
W6_AVX void w6_avx_ls_w128(uint8_t* ls, uint32_t lsa, u128 val) {
    uint8_t* p = ls + (lsa & 0x3FFF0u);
    const __m128i bs = _mm_setr_epi8(3,2,1,0, 7,6,5,4, 11,10,9,8, 15,14,13,12);
    _mm_storeu_si128((__m128i*)p, _mm_shuffle_epi8(w6_ai(val), bs));
}
W6_AVX __m256d w6_ad(__m128i v) { return _mm256_cvtps_pd(_mm_castsi128_ps(v)); }
W6_AVX u128 w6_around(__m256d v) { return w6_au(_mm_castps_si128(_mm256_cvtpd_ps(v))); }
W6_AVX u128 w6_avx_fma(u128 a, u128 b, u128 c) {
    return w6_around(_mm256_add_pd(_mm256_mul_pd(w6_ad(w6_ai(a)), w6_ad(w6_ai(b))), w6_ad(w6_ai(c))));
}
W6_AVX u128 w6_avx_fms(u128 a, u128 b, u128 c) {
    return w6_around(_mm256_sub_pd(_mm256_mul_pd(w6_ad(w6_ai(a)), w6_ad(w6_ai(b))), w6_ad(w6_ai(c))));
}
W6_AVX u128 w6_avx_fnms(u128 a, u128 b, u128 c) {
    return w6_around(_mm256_sub_pd(w6_ad(w6_ai(c)), _mm256_mul_pd(w6_ad(w6_ai(a)), w6_ad(w6_ai(b)))));
}
W6_AVX u128 w6_avx_shufb(u128 a, u128 b, u128 c) {
    __m128i ctl = w6_ai(c), idx = _mm_xor_si128(ctl, _mm_set1_epi8(3));
    __m128i sel = _mm_and_si128(_mm_slli_epi16(ctl, 3), _mm_set1_epi8(-128));
    __m128i l = _mm_shuffle_epi8(w6_ai(a), _mm_or_si128(idx, sel));
    __m128i r = _mm_shuffle_epi8(w6_ai(b), _mm_or_si128(idx, _mm_xor_si128(sel, _mm_set1_epi8(-128))));
    __m128i sp = _mm_setr_epi8(0,0,0,0, 0,0,0,0, 0,0,0,0, -1,-1,-128,-128);
    __m128i hi = _mm_and_si128(_mm_srli_epi16(ctl, 4), _mm_set1_epi8(15));
    return w6_au(_mm_or_si128(_mm_or_si128(l, r), _mm_shuffle_epi8(sp, hi)));
}
W6_AVX u128 w6_avx_shl(u128 a, u128 b) {
    return w6_au(_mm_sllv_epi32(w6_ai(a), _mm_and_si128(w6_ai(b), _mm_set1_epi32(63))));
}
W6_AVX u128 w6_avx_rot(u128 a, u128 b) {
    __m128i A = w6_ai(a), l = _mm_and_si128(w6_ai(b), _mm_set1_epi32(31));
    return w6_au(_mm_or_si128(_mm_sllv_epi32(A, l), _mm_srlv_epi32(A, _mm_sub_epi32(_mm_set1_epi32(32), l))));
}
W6_AVX u128 w6_avx_rotm(u128 a, u128 b) {
    __m128i sh = _mm_and_si128(_mm_sub_epi32(_mm_setzero_si128(), w6_ai(b)), _mm_set1_epi32(63));
    return w6_au(_mm_srlv_epi32(w6_ai(a), sh));
}
W6_AVX u128 w6_avx_rotma(u128 a, u128 b) {
    __m128i sh = _mm_and_si128(_mm_sub_epi32(_mm_setzero_si128(), w6_ai(b)), _mm_set1_epi32(63));
    return w6_au(_mm_srav_epi32(w6_ai(a), sh));
}
#undef W6_AVX
__attribute__((target("xsave"), noinline))
static int w6_check_avx2_hw(void) {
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
static inline int w6_avx2_enabled(void) {
    static int cached = -1;
    if (cached < 0) {
        const char* e = getenv("GT5P_SPU_W6_AVX2");
        cached = (!(e && e[0] == '0' && !e[1]) && w6_check_avx2_hw()) ? 1 : 0;
    }
    return cached;
}
#endif
#endif
"""


def parse_functions(lines):
    header, funcs, footer = [], [], []
    i, n = 0, len(lines)
    while i < n and not FN_RE.match(lines[i]):
        header.append(lines[i])
        i += 1
    while i < n:
        m = FN_RE.match(lines[i])
        if not m:
            footer.append(lines[i])
            i += 1
            continue
        full_name, img, addr = m.group(1), m.group(2), m.group(3).upper()
        i += 1
        body = []
        while i < n and lines[i].rstrip() != "}":
            body.append(lines[i])
            i += 1
        i += 1
        funcs.append((full_name, img, addr, body))
    return header, funcs, footer


def region_has_backedge(members, reg_lines):
    bb_idx = {m: i for i, m in enumerate(members)}
    cur = -1
    for line in reg_lines:
        mb = re.match(r"^BB_([0-9A-F]+):", line)
        if mb:
            cur = bb_idx.get(mb.group(1), -1)
        for mg in re.finditer(r"goto BB_([0-9A-F]+);", line):
            t = mg.group(1)
            if t in bb_idx and bb_idx[t] <= cur:
                return True
        if re.search(r"goto loc_[0-9A-F]+;", line):
            return True
    return False


def can_promote_region(reg_lines, fn_prefix):
    txt = "".join(reg_lines)
    if any(tok in txt for tok in FORBIDDEN_PROMO):
        return False
    # Strip verified spu_drain_call blocks before checking for bare calls / host_depth
    stripped = DRAIN_CALL_RE.sub("", txt)
    if "spu_drain_call" in stripped or "spu_img_restore" in stripped or "ctx->host_depth" in stripped:
        return False
    if re.search(rf"(?<!return ){re.escape(fn_prefix)}[0-9A-Fa-f]{{8}}\(ctx\);", stripped):
        return False
    # Reject any narrow union access other than ._u32[0]
    for m in re.finditer(r"ctx->gpr\[\d+\]\.([A-Za-z0-9_\[\]]+)", txt):
        if m.group(1) != "_u32[0]":
            return False
    return True


def promote_region_lines(members, reg_lines, use_avx2=False):
    """Promote hot registers to __m128i locals (<=14 total -> all, else top-14 written)."""
    txt = "".join(reg_lines)
    counts = collections.Counter(int(x) for x in GPR_REF.findall(txt))
    written = {int(x) for x in GPR_WRITE.findall(txt)}
    if not written:
        return None
    if len(counts) <= 14:
        promo = sorted(counts.keys())
    else:
        promo = sorted(
            sorted(written, key=lambda r: (-counts[r], r))[:14]
        )
    pset = set(promo)
    pwrites = sorted(r for r in promo if r in written)
    uses_ls = ("spu_ls_read128(" in txt) or ("spu_ls_write128(" in txt)
    fn_ru = "w6_au" if use_avx2 else "w6_ru"
    fn_rx = "w6_ai" if use_avx2 else "w6_rx"
    fn_u32 = "w6_au32" if use_avx2 else "w6_u32"
    fn_lsr = "w6_avx_ls_r128" if use_avx2 else "w6_ls_r128"
    fn_lsw = "w6_avx_ls_w128" if use_avx2 else "w6_ls_w128"

    flush = " ".join(f"_mm_storeu_si128((__m128i*)&ctx->gpr[{r}], r{r});" for r in pwrites)
    reload_all = " ".join(f"r{r} = _mm_loadu_si128((const __m128i*)&ctx->gpr[{r}]);" for r in promo)

    def rewrite_line(line):
        # 1. Replace ctx->gpr[N] = RHS; for promoted N
        m_asn = re.match(r"^(\s*)ctx->gpr\[(\d+)\]\s*=\s*(.+?);(\s*)$", line)
        if m_asn and int(m_asn.group(2)) in pset:
            ind, rnum, rhs, tail = m_asn.group(1), int(m_asn.group(2)), m_asn.group(3), m_asn.group(4)
            rhs = GPR_U32.sub(lambda mm: f"{fn_u32}(r{mm.group(1)})" if int(mm.group(1)) in pset else mm.group(0), rhs)
            rhs = GPR_PLAIN.sub(lambda mm: f"{fn_ru}(r{mm.group(1)})" if int(mm.group(1)) in pset else mm.group(0), rhs)
            out_l = f"{ind}r{rnum} = {fn_rx}({rhs});{tail}"
        else:
            # Handle lines that may contain inline assignments before exits (e.g. ctx->gpr[126] = spu_link(...); { ... return; })
            def sub_inline_asn(mm):
                rn = int(mm.group(1))
                if rn not in pset:
                    return mm.group(0)
                rhs = mm.group(2)
                rhs = GPR_U32.sub(lambda x: f"{fn_u32}(r{x.group(1)})" if int(x.group(1)) in pset else x.group(0), rhs)
                rhs = GPR_PLAIN.sub(lambda x: f"{fn_ru}(r{x.group(1)})" if int(x.group(1)) in pset else x.group(0), rhs)
                return f"r{rn} = {fn_rx}({rhs});"

            out_l = re.sub(r"ctx->gpr\[(\d+)\]\s*=\s*([^;]+);", sub_inline_asn, line)
            out_l = GPR_U32.sub(lambda mm: f"{fn_u32}(r{mm.group(1)})" if int(mm.group(1)) in pset else mm.group(0), out_l)
            out_l = GPR_PLAIN.sub(lambda mm: f"{fn_ru}(r{mm.group(1)})" if int(mm.group(1)) in pset else mm.group(0), out_l)

        if uses_ls:
            out_l = out_l.replace("spu_ls_read128(ctx, ", f"{fn_lsr}(_ls, ")
            out_l = out_l.replace("spu_ls_write128(ctx, ", f"{fn_lsw}(_ls, ")
        if use_avx2:
            for old, new in AVX2_SUBST:
                out_l = out_l.replace(old, new)

        # Flush promoted writes before any spu_drain_call and reload all promoted locals after
        if "spu_drain_call(" in out_l:
            def wrap_drain(mm):
                blk = mm.group(0)
                return f"{{ {flush} {blk} {reload_all} }}"
            out_l = DRAIN_CALL_RE.sub(wrap_drain, out_l)

        # Flush before every exit path
        if flush and ("return" in out_l or "SPU_RET" in out_l):
            out_l = re.sub(
                r"__attribute__\(\(musttail\)\)\s+return\s+([A-Za-z0-9_]+\(ctx\));",
                rf"{{ {flush} __attribute__((musttail)) return \1; }}",
                out_l,
            )
            out_l = re.sub(
                r"(?<!musttail\)\) )\breturn;",
                rf"{{ {flush} return; }}",
                out_l,
            )
            out_l = out_l.replace("SPU_RET(ctx);", f"{{ {flush} SPU_RET(ctx); }}")
            out_l = re.sub(
                r"SPU_RET_REG\(ctx,\s*(\d+)\);",
                rf"{{ {flush} SPU_RET_REG(ctx, \1); }}",
                out_l,
            )
        return out_l

    decls = []
    if uses_ls:
        decls.append("        uint8_t* const _ls = ctx->ls;\n")
    for r in promo:
        decls.append(f"        __m128i r{r} = _mm_loadu_si128((const __m128i*)&ctx->gpr[{r}]);\n")

    body = [rewrite_line(l) for l in reg_lines]
    # Safety check: no unrewritten narrow access on promoted local
    joined = "".join(body)
    if re.search(r"\br\d+\._", joined):
        return None
    return decls, body, len(promo), len(pwrites)


def merge_file(path: Path, mode: str, max_blocks: int = 16, max_indeg: int = 4, switched: bool = False):
    orig = path.with_suffix(".c.w6merge.orig")
    text = path.read_text(encoding="utf-8", errors="replace")
    already = MARK in text
    if mode == "--restore":
        if orig.is_file():
            path.write_text(orig.read_text(encoding="utf-8"), encoding="utf-8", newline="")
            orig.unlink()
            print(f"{path.parent.name}: restored")
        return
    if already:
        if mode == "--check":
            print(f"{path.parent.name}: already merged")
        return
    if mode == "--check":
        print(f"{path.parent.name}: needs patching")
        return

    orig.write_text(text, encoding="utf-8", newline="")
    lines = text.splitlines(keepends=True)
    header, funcs, footer = parse_functions(lines)
    if not funcs:
        return
    if switched:   # spu_region.py's functions stand between the blocks that call them: before all of them here
        keep, region = [], False
        for l in footer:
            region = region or l.startswith("/* spu_region begin */")
            (header if region or "/* spu_region */" in l else keep).append(l)
            region = region and not l.startswith("/* spu_region end */")
        footer = keep
    img = funcs[0][1]
    fn_prefix = f"gt5p_{img}_spu_func_"
    tail_re = re.compile(rf"__attribute__\(\(musttail\)\) return {fn_prefix}([0-9A-Fa-f]{{8}})\(ctx\);")
    call_re = re.compile(rf"(?<!return ){fn_prefix}([0-9A-Fa-f]{{8}})\(ctx\);")

    body_map = {addr: body for _, _, addr, body in funcs}
    order = [addr for _, _, addr, _ in funcs]
    called = set()
    hooked = {
        a for a, body in body_map.items()
        if any(
            m in l
            for l in body
            for m in ("/* spu_native_patch */", "/* spu_regpromo */", "/* spu_region */", "/* spu_selfloop */")
        )
    }
    edges = []
    indeg = collections.Counter()
    for a, body in body_map.items():
        btxt = "".join(body)
        for m in call_re.finditer(btxt):
            called.add(m.group(1).upper())
        seen_t = set()
        for m in tail_re.finditer(btxt):
            t = m.group(1).upper()
            if t in body_map and t != a and t not in seen_t:
                seen_t.add(t)
                edges.append((a, t))
                indeg[t] += 1

    edges.sort(key=lambda e: abs(int(e[0], 16) - int(e[1], 16)))
    parent = {a: a for a in order}
    comp_size = {a: 1 for a in order}

    def find(x):
        while parent[x] != x:
            parent[x] = parent[parent[x]]
            x = parent[x]
        return x

    for a, t in edges:
        if a in hooked or t in hooked or t in called or indeg[t] > max_indeg or abs(int(a, 16) - int(t, 16)) > 0x1000:
            continue
        ra, rt = find(a), find(t)
        if ra != rt and comp_size[ra] + comp_size[rt] <= max_blocks:
            parent[rt] = ra
            comp_size[ra] += comp_size[rt]

    comps = collections.defaultdict(list)
    for a in order:
        comps[find(a)].append(a)

    out = [f"{MARK}\n"] + list(header) + [PROMO_PREAMBLE + "\n"]
    if switched:
        out.append("extern volatile int g_gt5p_spu_merge;   /* gt5p_ab.cpp */\n")
    else:
        out.append("extern volatile int g_gt5p_spu_merge_flat;   /* gt5p_ab.cpp */\n")
    region_of, flat = {}, set()
    merged_count = 0
    promo_count = 0
    avx2_count = 0
    goto_edges = 0
    total_tail_edges = 0

    uncond_tail = re.compile(
        rf"^(\s*)\{{\s*ctx->pc\s*=\s*0x[0-9A-Fa-f]+;\s*__attribute__\(\(musttail\)\)\s*return\s*{fn_prefix}([0-9A-Fa-f]{{8}})\(ctx\);\s*\}}\s*$"
    )
    cond_tail = re.compile(
        rf"^(\s*)if\s*\((.+?)\)\s*\{{\s*ctx->pc\s*=\s*0x[0-9A-Fa-f]+;\s*__attribute__\(\(musttail\)\)\s*return\s*{fn_prefix}([0-9A-Fa-f]{{8}})\(ctx\);\s*\}}\s*$"
    )
    back_tail = re.compile(
        rf"^(\s*)if\s*\((.+?)\)\s*\{{\s*ctx->pc\s*=\s*(0x[0-9A-Fa-f]+);\s*if\s*\((.+?)\)\s*\{{\s*g_spu_trampoline_fn\s*=\s*({fn_prefix}[0-9A-Fa-f]{{8}});\s*return;\s*\}}\s*__attribute__\(\(musttail\)\)\s*return\s*{fn_prefix}([0-9A-Fa-f]{{8}})\(ctx\);\s*\}}\s*$"
    )
    uncond_back_tail = re.compile(
        rf"^(\s*)\{{\s*ctx->pc\s*=\s*(0x[0-9A-Fa-f]+);\s*if\s*\((.+?)\)\s*\{{\s*g_spu_trampoline_fn\s*=\s*({fn_prefix}[0-9A-Fa-f]{{8}});\s*return;\s*\}}\s*__attribute__\(\(musttail\)\)\s*return\s*{fn_prefix}([0-9A-Fa-f]{{8}})\(ctx\);\s*\}}\s*$"
    )

    for root_a, members in comps.items():
        has_self = any(tail_re.search(l) and tail_re.search(l).group(1).upper() == root_a for l in body_map[root_a])
        if len(members) == 1 and not has_self:
            continue
        mset = set(members)
        reg_name = f"gt5p_{img}_w6reg_{members[0]}"
        for m in members:
            region_of[m] = reg_name

        reg_lines = []
        for m in members:
            reg_lines.append(f"BB_{m}:\n")
            for l in body_map[m]:
                if tail_re.search(l):
                    total_tail_edges += 1
                mm = uncond_tail.match(l)
                if mm and mm.group(2).upper() in mset:
                    goto_edges += 1
                    reg_lines.append(f"{mm.group(1)}goto BB_{mm.group(2).upper()};\n")
                    continue
                mm = cond_tail.match(l)
                if mm and mm.group(3).upper() in mset:
                    goto_edges += 1
                    reg_lines.append(f"{mm.group(1)}if ({mm.group(2)}) goto BB_{mm.group(3).upper()};\n")
                    continue
                mm = back_tail.match(l)
                if mm and mm.group(6).upper() in mset:
                    goto_edges += 1
                    reg_lines.append(
                        f"{mm.group(1)}if ({mm.group(2)}) {{ if ({mm.group(4)}) {{ ctx->pc = {mm.group(3)}; g_spu_trampoline_fn = {mm.group(5)}; return; }} goto BB_{mm.group(6).upper()}; }}\n"
                    )
                    continue
                mm = uncond_back_tail.match(l)
                if mm and mm.group(5).upper() in mset:
                    goto_edges += 1
                    reg_lines.append(
                        f"{mm.group(1)}{{ if ({mm.group(3)}) {{ ctx->pc = {mm.group(2)}; g_spu_trampoline_fn = {mm.group(4)}; return; }} goto BB_{mm.group(5).upper()}; }}\n"
                    )
                    continue
                reg_lines.append(l)

        switch_lines = ["        switch (ctx->pc & 0x3FFFCu) {\n"]
        for m in members:
            switch_lines.append(f"        case 0x{m}u: goto BB_{m};\n")
        switch_lines.append("        default: return;\n")
        switch_lines.append("        }\n")

        promoted_sse = None
        promoted_avx = None
        if region_has_backedge(members, reg_lines) and can_promote_region(reg_lines, fn_prefix):
            promoted_sse = promote_region_lines(members, reg_lines, use_avx2=False)
            if promoted_sse is not None:
                promo_count += 1
                reg_txt = "".join(reg_lines)
                if any(old in reg_txt for old, _ in AVX2_SUBST):
                    promoted_avx = promote_region_lines(members, reg_lines, use_avx2=True)
                    if promoted_avx is not None:
                        avx2_count += 1

        if promoted_sse is None:      # no loop with its registers in locals: joining gains nothing here, and every
            if switched:              # way in costs a jump table
                for m in members:
                    del region_of[m]
                continue
            flat.update(members)      # as before with GT5P_SPU_MERGE_FLAT=1
        merged_count += 1

        if promoted_avx is not None:
            decls_a, body_a, _, _ = promoted_avx
            out.append("#if defined(SPU_LS_NO_PROBES) && defined(__SSE4_1__) && defined(W6_HAVE_AVX2)\n")
            out.append('__attribute__((target("avx2,no-fma"), noinline))\n')
            out.append(f"static void {reg_name}_avx2(spu_context* __restrict ctx) {{\n")
            out.extend(decls_a)
            out.extend(switch_lines)
            out.extend(body_a)
            out.append("}\n")
            out.append("#endif\n")

        out.append(f"static void {reg_name}(spu_context* __restrict ctx) {{\n")
        if promoted_sse is not None:
            decls_s, body_s, _, _ = promoted_sse
            if promoted_avx is not None:
                out.append("#if defined(SPU_LS_NO_PROBES) && defined(__SSE4_1__) && defined(W6_HAVE_AVX2)\n")
                out.append(f"        if (w6_avx2_enabled()) {{ __attribute__((musttail)) return {reg_name}_avx2(ctx); }}\n")
                out.append("#endif\n")
            out.append("#if defined(SPU_LS_NO_PROBES) && defined(__SSE4_1__)\n")
            out.extend(decls_s)
            out.extend(switch_lines)
            out.extend(body_s)
            out.append("#else\n")
            out.extend(switch_lines)
            out.extend(reg_lines)
            out.append("#endif\n")
        else:
            out.extend(switch_lines)
            out.extend(reg_lines)
        out.append("}\n\n")

    for full_name, _, addr, body in funcs:
        if addr in region_of and switched:
            out.append(f"void {full_name}(spu_context* ctx) {{\n"
                       f"        if (__builtin_expect(g_gt5p_spu_merge, 1)) {{ ctx->pc = 0x{addr}u; __attribute__((musttail)) return {region_of[addr]}(ctx); }}\n")
            out.extend(body)
            out.append("}\n")
        elif addr in flat:
            out.append(f"void {full_name}(spu_context* ctx) {{\n"
                       f"        if (__builtin_expect(g_gt5p_spu_merge_flat, 0)) {{ ctx->pc = 0x{addr}u; __attribute__((musttail)) return {region_of[addr]}(ctx); }}\n")
            out.extend(body)
            out.append("}\n")
        elif addr in region_of:
            out.append(f"void {full_name}(spu_context* ctx) {{ ctx->pc = 0x{addr}u; __attribute__((musttail)) return {region_of[addr]}(ctx); }}\n")
        else:
            out.append(f"void {full_name}(spu_context* ctx) {{\n")
            out.extend(body)
            out.append("}\n")

    out.extend(footer)
    path.write_text("".join(out), encoding="utf-8", newline="")
    print(f"{img}: merged {len(region_of)}/{len(funcs)} blocks into {merged_count} regions "
          f"({len(flat)} blocks in regions without a loop, promo={promo_count}, avx2={avx2_count}, {goto_edges}/{total_tail_edges} tail edges -> goto)")


def main():
    mode = sys.argv[1] if len(sys.argv) > 1 else ""
    if mode not in ("", "--check", "--restore"):
        sys.exit(__doc__)
    for name in TARGETS:
        f = GEN / name / "spu_recomp.c"
        if f.exists():
            merge_file(f, mode)
    for name in TARGETS_SWITCHED:
        f = GEN / name / "spu_recomp.c"
        if f.exists():
            merge_file(f, mode, switched=True)


if __name__ == "__main__":
    main()
