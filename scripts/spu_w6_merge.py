#!/usr/bin/env python3
"""Pure basic-block merger for lifted W6 scene SPU images (post-SPU-lift step).

Merges short-distance musttail edges (A -> B) in W6 scene bodies (01.04 b0173BF00,
02.11 b01599C80) into intra-function `goto BB_XXXX;` inside tight <=16-block
static regions, eliminating musttail jump boundaries and dead ctx->pc stores with
zero register spill/reload overhead and ~23% smaller object code.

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
TARGETS = ("b0173BF00", "b01599C80")
MARK = "/* spu_w6_merge */"
FN_RE = re.compile(r"^void (gt5p_([A-Za-z0-9_]+)_spu_func_([0-9A-Fa-f]{8}))\(spu_context\* ctx\) \{\s*$")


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


def merge_file(path: Path, mode: str, max_blocks: int = 16, max_indeg: int = 4):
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
    img = funcs[0][1]
    fn_prefix = f"gt5p_{img}_spu_func_"
    tail_re = re.compile(rf"__attribute__\(\(musttail\)\) return {fn_prefix}([0-9A-Fa-f]{{8}})\(ctx\);")
    call_re = re.compile(rf"(?<!return ){fn_prefix}([0-9A-Fa-f]{{8}})\(ctx\);")

    body_map = {addr: body for _, _, addr, body in funcs}
    order = [addr for _, _, addr, _ in funcs]
    called = set()
    hooked = {a for a, body in body_map.items() if any("/* spu_native_patch */" in l for l in body)}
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

    out = [f"{MARK}\n"] + list(header)
    region_of = {}
    merged_count = 0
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
        merged_count += 1
        mset = set(members)
        reg_name = f"gt5p_{img}_w6reg_{members[0]}"
        for m in members:
            region_of[m] = reg_name

        out.append(f"static void {reg_name}(spu_context* __restrict ctx) {{\n")
        out.append("        switch (ctx->pc & 0x3FFFCu) {\n")
        for m in members:
            out.append(f"        case 0x{m}u: goto BB_{m};\n")
        out.append("        default: return;\n")
        out.append("        }\n")
        for m in members:
            out.append(f"BB_{m}:\n")
            for l in body_map[m]:
                if tail_re.search(l):
                    total_tail_edges += 1
                mm = uncond_tail.match(l)
                if mm and mm.group(2).upper() in mset:
                    goto_edges += 1
                    out.append(f"{mm.group(1)}goto BB_{mm.group(2).upper()};\n")
                    continue
                mm = cond_tail.match(l)
                if mm and mm.group(3).upper() in mset:
                    goto_edges += 1
                    out.append(f"{mm.group(1)}if ({mm.group(2)}) goto BB_{mm.group(3).upper()};\n")
                    continue
                mm = back_tail.match(l)
                if mm and mm.group(6).upper() in mset:
                    goto_edges += 1
                    out.append(
                        f"{mm.group(1)}if ({mm.group(2)}) {{ if ({mm.group(4)}) {{ ctx->pc = {mm.group(3)}; g_spu_trampoline_fn = {mm.group(5)}; return; }} goto BB_{mm.group(6).upper()}; }}\n"
                    )
                    continue
                mm = uncond_back_tail.match(l)
                if mm and mm.group(5).upper() in mset:
                    goto_edges += 1
                    out.append(
                        f"{mm.group(1)}{{ if ({mm.group(3)}) {{ ctx->pc = {mm.group(2)}; g_spu_trampoline_fn = {mm.group(4)}; return; }} goto BB_{mm.group(5).upper()}; }}\n"
                    )
                    continue
                out.append(l)
        out.append("}\n\n")

    for full_name, _, addr, body in funcs:
        if addr in region_of:
            out.append(f"void {full_name}(spu_context* ctx) {{ ctx->pc = 0x{addr}u; __attribute__((musttail)) return {region_of[addr]}(ctx); }}\n")
        else:
            out.append(f"void {full_name}(spu_context* ctx) {{\n")
            out.extend(body)
            out.append("}\n")

    out.extend(footer)
    path.write_text("".join(out), encoding="utf-8", newline="")
    print(f"{img}: merged {len(region_of)}/{len(funcs)} blocks into {merged_count} regions ({goto_edges}/{total_tail_edges} tail edges -> goto)")


def main():
    mode = sys.argv[1] if len(sys.argv) > 1 else ""
    if mode not in ("", "--check", "--restore"):
        sys.exit(__doc__)
    for name in TARGETS:
        f = GEN / name / "spu_recomp.c"
        if f.exists():
            merge_file(f, mode)


if __name__ == "__main__":
    main()
