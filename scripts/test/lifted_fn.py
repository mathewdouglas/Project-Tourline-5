"""Single lifted SPU functions for offline tests, as the lifter wrote them.

The post-lift steps add marked lines (native hooks, regions) or rewrite loops (spu_selfloop.py, which keeps the
source it started from beside its result). `original` gives a function without any of that, with every exit turned
into a plain return that sets ctx->pc as the exit would, so a test can run it alone.
"""
import re
from pathlib import Path

TAIL = re.compile(r"__attribute__\(\(musttail\)\)\s+return\s+[A-Za-z_]\w*\(ctx\);")
PLAIN_TAIL = re.compile(r"\breturn\s+[A-Za-z_]\w*\(ctx\);")
TRAMP = re.compile(r"g_spu_trampoline_fn\s*=\s*[A-Za-z_]\w*;")
RET = re.compile(r"SPU_RET\(ctx\);")
RET_REG = re.compile(r"SPU_RET_REG\(ctx,\s*(\d+)\);")
MARKS = ("/* spu_native_patch */", "/* spu_region */")


def stopify(line):
    """An exit that sets ctx->pc / ctx->int_enable as before and then returns."""
    line = TAIL.sub("return;", line)
    line = PLAIN_TAIL.sub("return;", line)
    line = TRAMP.sub("(void)0;", line)
    line = RET.sub("{ ctx->pc = ctx->gpr[0]._u32[0]; return; }", line)
    return RET_REG.sub(lambda m: "{ ctx->pc = ctx->gpr[%s]._u32[0]; return; }" % m.group(1), line)


def source(image_dir):
    """The lifted source of an image before spu_selfloop.py."""
    image_dir = Path(image_dir)
    before = image_dir / "spu_recomp.c.selfloop.orig"
    return (before if before.exists() else image_dir / "spu_recomp.c").read_text(encoding="utf-8")


def body(text, image, block):
    """The lines of a function, without what the post-lift steps added."""
    lines = text.split("\n")
    start = lines.index(f"void gt5p_{image}_spu_func_{block:08X}(spu_context* ctx) {{")
    end = lines.index("}", start + 1)
    return [l for l in lines[start + 1:end] if not any(m in l for m in MARKS)]


def original(text, image, block, suffix="_oc"):
    """The function on its own, as `static void <name><suffix>`, exits as plain returns."""
    return "\n".join([f"static void gt5p_{image}_spu_func_{block:08X}{suffix}(spu_context* ctx) {{"]
                     + [stopify(l) for l in body(text, image, block)] + ["}"])
