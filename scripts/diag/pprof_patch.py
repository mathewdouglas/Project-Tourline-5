"""Wrap lifted PPU functions in GT5P_PPROF probes (src/gt5p_pprof.cpp), for a diagnostic build.

    .venv\\Scripts\\python scripts\\diag\\pprof_patch.py [--all] [--min-lines N] [--range lo-hi ...] [--dry]
    .venv\\Scripts\\python scripts\\diag\\pprof_patch.py --restore

Each selected `void func_X(ppu_context* ctx) {` becomes a small wrapper that, while the
profiler is armed, calls gt5p_pp_enter(X), the original body (renamed func_X__pp,
noinline), and gt5p_pp_exit(token). Unarmed it is one load and a tail jump.

By default a function is wrapped when its body calls something (a lifted function, an
indirect call, an HLE import or a syscall) or has at least --min-lines lines (30): small
call-free leaves are left alone, so their time counts in their caller and their probes
do not inflate it. --all wraps every function.

Originals are moved to generated/<file>.ppf_orig; --restore moves them back (their own
timestamps, so an existing build of the unpatched source stays current) and keeps the
patched copies as <file>.ppf_patched; --reapply swaps those back in without making
build_pprof recompile them. Build
the patched source in its own build directory (scripts\\build.cmd with -B build_pprof,
or the CMake binary dir of your choice), never into build/.
"""
import argparse, glob, os, re, sys

GEN = os.path.join(os.path.dirname(__file__), "..", "..", "generated")
PRE = ('extern "C" volatile int g_gt5p_pp_on;\n'
       'extern "C" unsigned int gt5p_pp_enter(unsigned int);\n'
       'extern "C" void gt5p_pp_exit(unsigned int);\n')
HEAD = re.compile(r"^void func_([0-9A-F]{8})\(ppu_context\* ctx\) \{(\r?\n)", re.M)
CALL = re.compile(r"\bfunc_[0-9A-F]{8}\(ctx\)|ps3_indirect_call\(|ps3_indirect_tail\(|ps3_hle_call\(|lv2_syscall\(")

def restore():
    """Put the originals back. Files are moved, never rewritten, so each keeps its own
    timestamp: the unpatched build stays current, and the patched copy is kept as
    <file>.ppf_patched for --reapply."""
    for o in glob.glob(os.path.join(GEN, "*.ppf_orig")):
        dst = o[:-len(".ppf_orig")]
        os.replace(dst, dst + ".ppf_patched")
        os.replace(o, dst)
        print("restored", os.path.basename(dst))

def reapply():
    """Swap the kept patched copies back in (with their own timestamps, so a build
    directory that compiled them does not recompile them)."""
    for pt in glob.glob(os.path.join(GEN, "*.ppf_patched")):
        dst = pt[:-len(".ppf_patched")]
        if os.path.exists(dst + ".ppf_orig"):
            sys.exit(f"{dst} is already patched")
        os.replace(dst, dst + ".ppf_orig")
        os.replace(pt, dst)
        print("reapplied", os.path.basename(dst))

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--restore", action="store_true")
    ap.add_argument("--reapply", action="store_true")
    ap.add_argument("--all", action="store_true")
    ap.add_argument("--min-lines", type=int, default=30)
    ap.add_argument("--range", action="append", default=[])
    ap.add_argument("--dry", action="store_true")
    a = ap.parse_args()
    if a.restore:
        restore(); return
    if a.reapply:
        reapply(); return
    ranges = [tuple(int(x, 16) for x in r.split("-")) for r in a.range]
    tot = seen = 0
    for f in sorted(glob.glob(os.path.join(GEN, "ppu_recomp_*.cpp"))):
        if os.path.exists(f + ".ppf_orig"):
            sys.exit(f"{f} is already patched; --restore first")
        src = open(f, encoding="latin-1", newline="").read()
        heads = list(HEAD.finditer(src))
        out, last, n = [], 0, 0
        for i, m in enumerate(heads):
            seen += 1
            addr = int(m.group(1), 16)
            end = heads[i + 1].start() if i + 1 < len(heads) else len(src)
            body = src[m.end():end]
            if ranges and not any(lo <= addr < hi for lo, hi in ranges):
                continue
            if not a.all and not CALL.search(body) and body.count("\n") < a.min_lines:
                continue
            nl, x = m.group(2), m.group(1)
            wrap = (f"static __declspec(noinline) void func_{x}__pp(ppu_context* ctx);{nl}"
                    f"void func_{x}(ppu_context* ctx) {{ if (__builtin_expect(g_gt5p_pp_on, 0)) "
                    f"{{ const unsigned int _pt = gt5p_pp_enter(0x{x}u); func_{x}__pp(ctx); gt5p_pp_exit(_pt); }} else func_{x}__pp(ctx); }}{nl}"
                    f"static __declspec(noinline) void func_{x}__pp(ppu_context* ctx) {{{nl}")
            out.append(src[last:m.start()]); out.append(wrap); last = m.end(); n += 1
        out.append(src[last:])
        tot += n
        print(os.path.basename(f), n, "of", len(heads))
        if n and not a.dry:
            if os.path.exists(f + ".ppf_patched"):
                os.remove(f + ".ppf_patched")       # a stale copy from an older patch
            os.replace(f, f + ".ppf_orig")           # moved: keeps the original's timestamp
            open(f, "w", encoding="latin-1", newline="").write(PRE + "".join(out))
    print("wrapped", tot, "of", seen)

if __name__ == "__main__":
    main()
