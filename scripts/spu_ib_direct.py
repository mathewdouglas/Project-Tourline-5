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
WINDOW = 0x800
MAX_CAND = 8

TAIL = re.compile(r"ctx->pc = ctx->gpr\[(\d+)\]\._u32\[0\]; g_spu_trampoline_fn = spu_indirect_branch; return;")
FUNC = re.compile(r"^(?:static )?void gt5p_(\w+?)_(?:spu_func|region)_([0-9A-F]{8})\w*\(spu_context\* ctx\) \{")
ENTRY = re.compile(r"\{ 0x([0-9A-Fa-f]{8})u, (gt5p_\w+_spu_func_[0-9A-F]{8}) \},")
ILA = re.compile(r"spu_ila\(0x([0-9A-Fa-f]+)\)")
PATCHED = re.compile(r"\{ const uint32_t _ibt = ctx->gpr\[(\d+)\]\._u32\[0\] & 0x3FFFCu; .*? g_spu_trampoline_fn = spu_indirect_branch; return; \} " + re.escape(MARK))


def patch_file(path, mode):
    text = path.read_text(encoding="utf-8", errors="replace")
    lines = text.split("\n")
    if mode == "--restore":
        n = 0
        for i, l in enumerate(lines):
            if MARK in l:
                lines[i], k = PATCHED.subn(
                    lambda m: f"ctx->pc = ctx->gpr[{m.group(1)}]._u32[0]; g_spu_trampoline_fn = spu_indirect_branch; return;", l)
                n += k
        if n:
            path.write_text("\n".join(lines), encoding="utf-8", newline="")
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
    for i, l in enumerate(lines):
        m = FUNC.match(l)
        if m:
            cur = int(m.group(2), 16)
            continue
        if cur is None or MARK in l or not TAIL.search(l):
            continue
        near = sorted({v for a, v in consts if abs(a - cur) <= WINDOW}, key=lambda v: abs(v - cur))[:MAX_CAND]
        if not near:
            continue
        sites += 1
        cands_total += len(near)
        if mode == "--check":
            continue

        def repl(m, near=near, site=cur):
            r = m.group(1)
            cases = " ".join(f"case 0x{v:X}u: ctx->pc = 0x{v:X}; __attribute__((musttail)) return {entries[v]}(ctx);" for v in near)
            return (f"{{ const uint32_t _ibt = ctx->gpr[{r}]._u32[0] & 0x3FFFCu; ctx->pc = ctx->gpr[{r}]._u32[0]; "
                    f"if (spu_ib_direct_ok(ctx, 0x{site:X}u, _ibt)) switch (_ibt) {{ {cases} default: break; }} "
                    f"g_spu_trampoline_fn = spu_indirect_branch; return; }} {MARK}")
        lines[i] = TAIL.sub(repl, l)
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


if __name__ == "__main__":
    main()
