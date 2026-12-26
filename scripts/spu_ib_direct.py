#!/usr/bin/env python3
"""Direct dispatch for lifted SPU computed branches (post-SPU-lift step).

The lifter turns a `bi $rN` whose target it cannot prove into
    ctx->pc = ctx->gpr[N]._u32[0]; g_spu_trampoline_fn = spu_indirect_branch; return;
so every such branch returns to the drain loop, which calls
spu_indirect_branch, which looks the target up and calls it. GT5's job
bodies close their software-pipelined loops this way: the loop picks its next
block with `selb` between two `ila` constants and branches to the result
(body 0x0196FF40, 0x9418-0x9500). At Monza that was ~17 million branches a
second, and the drain and the lookup about 13% of the render lanes' time.

This rewrites each such tail in the job bodies (generated/spu_lifted/b*/) into
    { const uint32_t _ibt = ctx->gpr[N]._u32[0] & 0x3FFFCu; ctx->pc = ctx->gpr[N]._u32[0];
      if (spu_ib_direct_ok(ctx, SITE, _ibt)) switch (_ibt) {
          case A: ctx->pc = A; return <entry A>(ctx); ...   (tail calls)
          default: break; }
      g_spu_trampoline_fn = spu_indirect_branch; return; }
with the candidates A taken from the function entries this body loads with
`ila` within 0x800 bytes of the branch's block (at most 8, nearest first). A
target outside the list, or any condition spu_ib_direct_ok refuses (see
runtime/spu/spu_context.h; SPU_IB_DIRECT=1 turns it on), takes the trampoline
exactly as before. SITE is the address of the branch's block.

Run after spu_native_patch.py (and spu_regpromo.py / spu_region.py), after
every SPU lift. generated/ is not in the repo.

    python scripts/spu_ib_direct.py            # patch (idempotent)
    python scripts/spu_ib_direct.py --check    # count sites and candidates, change nothing
    python scripts/spu_ib_direct.py --restore  # undo
"""
import re
import sys
from pathlib import Path

GEN = Path(__file__).resolve().parent.parent / "generated" / "spu_lifted"
MARK = "/* spu_ib_direct */"
TBL_MARK = "/* spu_ib_direct_tbl */"
W6_TABLE_IMAGES = {"b0173BF00", "b01599C80"}
WINDOW = 0x800
MAX_CAND = 8

TAIL = re.compile(r"ctx->pc = ctx->gpr\[(\d+)\]\._u32\[0\]; g_spu_trampoline_fn = spu_indirect_branch; return;")
FUNC = re.compile(r"^(?:static )?void gt5p_(\w+?)_(?:spu_func|region)_([0-9A-F]{8})\w*\(spu_context\* ctx\) \{")
ENTRY = re.compile(r"\{ 0x([0-9A-Fa-f]{8})u, (gt5p_\w+_spu_func_[0-9A-F]{8}) \},")
ILA = re.compile(r"spu_ila\(0x([0-9A-Fa-f]+)\)")
PATCHED = re.compile(r"\{ const uint32_t _ibt = ctx->gpr\[(\d+)\]\._u32\[0\] & 0x3FFFCu; .*? g_spu_trampoline_fn = spu_indirect_branch; return; \} " + re.escape(MARK))
BISL_RAW = re.compile(
    r"(\{ uint32_t _bt = ctx->gpr\[\d+\]\._u32\[0\]; ctx->gpr\[0\] = spu_link\((0x[0-9A-Fa-f]+)\); int32_t _si = \(int32_t\)ctx->image_id; ctx->pc = _bt; ctx->host_depth\+\+; )spu_indirect_branch\(ctx\);"
)
BISL_PATCHED = re.compile(
    r"\{ uint32_t _ibt = _bt & 0x3FFFCu; void \(\*_f\)\(spu_context\*\) = spu_ib_direct_ok\(ctx, 0x[0-9A-Fa-f]+u, _ibt\) \? s_ib_fn\[_ibt >> 2\] : NULL; if \(_f\) \{ ctx->pc = _ibt; _f\(ctx\); \} else spu_indirect_branch\(ctx\); \} " + re.escape(TBL_MARK)
)


def patch_file(path, mode):
    text = path.read_text(encoding="utf-8", errors="replace")
    use_tbl = path.parent.name in W6_TABLE_IMAGES
    lines = text.split("\n")
    if mode != "--restore" and "/* spu_w6_merge */" in text:
        return 0, 0, 0      # this step ran before the merge; its copies of a block are not to be patched again
    if mode == "--restore":
        n = 0
        out = []
        for l in lines:
            if TBL_MARK in l and "static void (*s_ib_fn" in l:
                n += 1
                continue
            if TBL_MARK in l and "s_ib_fn[(e->addr >> 2)" in l:
                l = "        spu_register_function(e->addr, e->func);"
                n += 1
            if TBL_MARK in l and BISL_PATCHED.search(l):
                l, k = BISL_PATCHED.subn("spu_indirect_branch(ctx);", l)
                n += k
            if MARK in l:
                l, k = PATCHED.subn(
                    lambda m: f"ctx->pc = ctx->gpr[{m.group(1)}]._u32[0]; g_spu_trampoline_fn = spu_indirect_branch; return;", l)
                n += k
            out.append(l)
        if n:
            path.write_text("\n".join(out), encoding="utf-8", newline="")
        return n, 0, 0
    entries = {}
    for l in lines:
        m = ENTRY.search(l)
        if m:
            entries[int(m.group(1), 16)] = m.group(2)
    # ila constants by the address of the block they are in
    consts, cur = [], None
    for l in lines:
        m = FUNC.match(l)
        if m:
            cur = int(m.group(2), 16)
            continue
        if cur is not None:
            for c in ILA.findall(l):
                v = int(c, 16) & 0x3FFFC
                if v in entries:
                    consts.append((cur, v))
    sites = cands_total = 0
    cur = None
    has_tbl = any("static void (*s_ib_fn[0x10000])" in l for l in lines)
    for i, l in enumerate(lines):
        m = FUNC.match(l)
        if m:
            cur = int(m.group(2), 16)
            continue
        if cur is None:
            continue
        # Upgrade existing W6 switch-IB sites to use s_ib_fn fallback if needed
        if use_tbl and MARK in l and "default: break; }" in l:
            sites += 1
            if mode != "--check":
                lines[i] = l.replace(
                    "default: break; }",
                    "default: { void (*_f)(spu_context*) = s_ib_fn[_ibt >> 2]; if (_f) { ctx->pc = _ibt; __attribute__((musttail)) return _f(ctx); } break; } }",
                )
            continue
        # Direct bisl call sites on W6 table images
        if use_tbl and TBL_MARK not in l and BISL_RAW.search(l):
            sites += 1
            if mode != "--check":
                lines[i] = BISL_RAW.sub(
                    rf"\1{{ uint32_t _ibt = _bt & 0x3FFFCu; void (*_f)(spu_context*) = spu_ib_direct_ok(ctx, \2u, _ibt) ? s_ib_fn[_ibt >> 2] : NULL; if (_f) {{ ctx->pc = _ibt; _f(ctx); }} else spu_indirect_branch(ctx); }} {TBL_MARK}",
                    l,
                )
            continue
        if MARK in l or not TAIL.search(l):
            continue
        near = sorted({v for a, v in consts if abs(a - cur) <= WINDOW}, key=lambda v: abs(v - cur))[:MAX_CAND]
        if not near and not use_tbl:
            continue
        sites += 1
        cands_total += len(near)
        if mode == "--check":
            continue

        def repl(m, near=near, site=cur, use_tbl=use_tbl):
            r = m.group(1)
            cases = " ".join(f"case 0x{v:X}u: ctx->pc = 0x{v:X}; __attribute__((musttail)) return {entries[v]}(ctx);" for v in near)
            dflt = ("default: { void (*_f)(spu_context*) = s_ib_fn[_ibt >> 2]; if (_f) { ctx->pc = _ibt; __attribute__((musttail)) return _f(ctx); } break; }"
                    if use_tbl else "default: break;")
            return (f"{{ const uint32_t _ibt = ctx->gpr[{r}]._u32[0] & 0x3FFFCu; ctx->pc = ctx->gpr[{r}]._u32[0]; "
                    f"if (spu_ib_direct_ok(ctx, 0x{site:X}u, _ibt)) switch (_ibt) {{ {cases} {dflt} }} "
                    f"g_spu_trampoline_fn = spu_indirect_branch; return; }} {MARK}")
        lines[i] = TAIL.sub(repl, l)
    if use_tbl and not has_tbl:
        sites += 1
        if mode != "--check":
            # Insert static table before first lifted function definition and populate it in register()
            out = []
            inserted_decl = False
            for idx, l in enumerate(lines):
                if not inserted_decl and FUNC.match(l):
                    out.append(f"static void (*s_ib_fn[0x10000])(spu_context*); {TBL_MARK}")
                    inserted_decl = True
                if "spu_register_function(e->addr, e->func);" in l:
                    out.append(f"        {{ spu_register_function(e->addr, e->func); s_ib_fn[(e->addr >> 2) & 0xFFFFu] = e->func; }} {TBL_MARK}")
                else:
                    out.append(l)
            lines = out
    if mode != "--check" and sites:
        path.write_text("\n".join(lines), encoding="utf-8", newline="")
    return sites, cands_total, len(entries)


def main():
    mode = sys.argv[1] if len(sys.argv) > 1 else ""
    if mode not in ("", "--check", "--restore"):
        sys.exit(__doc__)
    tot_s = tot_c = 0
    for d in sorted(GEN.glob("b*")):
        f = d / "spu_recomp.c"
        if not f.exists():
            continue
        s, c, e = patch_file(f, mode)
        if s:
            what = "restored" if mode == "--restore" else "sites needs patching" if mode == "--check" else "sites"
            print(f"{d.name}: {s} {what}" + (f", {c} candidates" if mode != "--restore" else ""))
        tot_s += s; tot_c += c
    print(f"total: {tot_s} sites" + (f", {tot_c} candidates" if mode != "--restore" else "") + (" (check only)" if mode == "--check" else ""))
    return 1 if mode == "--check" and tot_s else 0


if __name__ == "__main__":
    sys.exit(main())
