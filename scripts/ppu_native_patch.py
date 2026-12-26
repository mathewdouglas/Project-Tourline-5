#!/usr/bin/env python3
"""Hook native replacements into lifted PPU functions (src/gt5p_ppu_native.cpp).

Each entry of "ppu_native_hooks" in config/targets.json, [guest function, native
function], gets one line at the top of the lifted function's body:

    if (<native>(ctx)) return;

so the native code runs first and the lifted body runs whenever it declines (returns 0).
Only whole functions with a single entry should be listed: the hook runs at the C entry
of func_<addr>, so a lifted fragment or a secondary entry would bypass it.

Required post-lift step for targets that list hooks (run after spin_patch.py);
generated/ is not in the repo.

    python scripts/ppu_native_patch.py            # patch (idempotent)
    python scripts/ppu_native_patch.py --check    # report, change nothing
    python scripts/ppu_native_patch.py --restore  # undo
"""
import re
import sys
from pathlib import Path

import target

GEN = Path(__file__).resolve().parent.parent / "generated"
MARK = "/* ppu_native_patch */"


def decl(fn):
    return 'extern "C" int %s(void* ctx); %s\n' % (fn, MARK)


def hook(fn):
    return "        if (%s(ctx)) return; %s\n" % (fn, MARK)


HOOK_LINE = re.compile(r"        if \(\w+\(ctx\)\) return; " + re.escape(MARK) + r"\r?\n")


def find_function(func):
    head = "void func_%s(ppu_context* ctx) {" % func
    for f in sorted(GEN.glob("ppu_recomp_*.cpp")):
        text = f.read_text(encoding="utf-8", errors="surrogateescape")
        if head in text:
            return f
    raise SystemExit(f"func_{func} not found in generated/")


def main():
    mode = sys.argv[1] if len(sys.argv) > 1 else ""
    hooks = target.TARGET.get("ppu_native_hooks", [])
    if not hooks:
        print(f"no ppu_native_hooks for {target.NAME}")
        return
    edited = {}
    bad = 0
    for func_s, fn in hooks:
        func = "%08X" % int(func_s, 16)
        f = find_function(func)
        text = edited.get(f) or f.read_text(encoding="utf-8", errors="surrogateescape")
        head = "void func_%s(ppu_context* ctx) {" % func
        start = text.find(head)
        nl = "\r\n" if text[start + len(head):start + len(head) + 2] == "\r\n" else "\n"
        body_at = start + len(head) + len(nl)
        line = hook(fn).replace("\n", nl)
        # Two hooks in one function stand one after the other: look past the others.
        at = body_at
        while not text.startswith(line, at):
            m = HOOK_LINE.match(text, at)
            if not m:
                break
            at = m.end()
        patched = text.startswith(line, at)
        if mode == "--check":
            print(f"func_{func} ({f.name}) -> {fn}: {'patched' if patched else 'NOT patched'}")
            bad += not patched
            continue
        if mode == "--restore":
            if patched:
                text = text[:at] + text[at + len(line):]
                print(f"func_{func}: restored")
        elif patched:
            print(f"func_{func}: already patched")
        else:
            text = text[:at] + line + text[at:]
            print(f"func_{func}: hooked to {fn}")
        d = decl(fn).replace("\n", nl)
        if mode == "--restore":
            if hook(fn).replace("\n", nl) not in text:
                text = text.replace(d, "")
        elif d not in text:
            last = 0
            for m in re.finditer(r"^#include [^\r\n]*\r?\n", text, re.M):
                if m.start() > 4000:
                    break
                last = m.end()
            text = text[:last] + d + text[last:]
        edited[f] = text
    if mode == "--check":
        return 1 if bad else 0
    for f, text in edited.items():
        f.write_text(text, encoding="utf-8", errors="surrogateescape", newline="")


if __name__ == "__main__":
    sys.exit(main())
