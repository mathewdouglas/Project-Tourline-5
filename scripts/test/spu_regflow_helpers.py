"""The insert helpers of scripts/spu_regflow.py (rf_insb/h/w/d) and its constant insert masks against the runtime's cbd/chd/cwd/cdd + shufb,
for every position and random registers.   python scripts/test/spu_regflow_helpers.py [--runtime DIR]
"""
import argparse, os, subprocess, sys, tempfile
from pathlib import Path
R = Path(__file__).resolve().parents[2]; sys.path[:0] = [str(R / "scripts"), str(R / "scripts/test")]; import spu_regflow as F, w6_replay as W
ap = argparse.ArgumentParser(); ap.add_argument("--runtime", default=os.environ.get("PS3RECOMP_DIR") or str(R / "scratch/runtime")); A = ap.parse_args(); rt = Path(A.runtime)
helpers = F.PREAMBLE[F.PREAMBLE.index("static __forceinline u128 RF_U"):]
helpers = "\n".join(l for l in helpers.split("\n") if not l.startswith(("#define RF_IRQ", "#define RF_TAIL", "#define RF_RET", "#define RF_CALL", "#define RF_ICALL", "    _f = ", "    spu_drain")))
masks = ",\n".join("{" + ",".join("{" + ",".join(map(str, F.insert_mask(k, p))) + "}" for p in range(16)) + "}" for k in "bhwd")
t = ["#include <stdio.h>\n#include <string.h>\n#include <smmintrin.h>\n#include \"spu_context.h\"\n#include \"spu_helpers.h\"\n", helpers, f"static const unsigned char M[4][16][16] = {{{masks}}};\n",
     "static unsigned s = 1; static unsigned rnd(void) { return s = s * 1664525u + 1013904223u; }\nint main(void) { int bad = 0, n = 0;\n for (int i = 0; i < 4000; i++) { u128 a, b, r, e, m, p = {0}; for (int k = 0; k < 4; k++) { a._u32[k] = rnd(); b._u32[k] = rnd(); }\n  unsigned pos = i < 64 ? i : rnd(); p._u32[0] = pos;\n"]
for i, (k, v) in enumerate((("b", "a._u32[0]"), ("h", "a._u32[0]"), ("w", "a._u32[0]"), ("d", "RF_X(a)"))):
    t.append(f"  m = spu_c{k}d(p, 0); e = spu_shufb(a, b, m); r = RF_U(rf_ins{k}(RF_X(b), {v}, pos)); n++; if (memcmp(&r, &e, 16)) {{ if (bad++ < 5) printf(\"{k} position %u differs\\n\", pos); }}\n"
             f"  for (int q = 0; q < 16; q++) if (m._u8[q ^ 3] != M[{i}][pos & 15][q]) {{ if (bad++ < 5) printf(\"mask {k} position %u differs\\n\", pos); break; }}\n")
t.append(" }\n printf(\"%d compared, %d differ\\n\", n, bad); return bad != 0; }\n")
with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as d:
    f = Path(d) / "t.c"; f.write_text("".join(t), encoding="utf-8")
    r = subprocess.run([W.CLANG_CL, "/nologo", "/O2", "/std:c17", "-MD", "-msse4.1", "-w", "-D_CRT_SECURE_NO_WARNINGS", *[f"-I{x}" for x in (rt / "runtime/spu", rt / "include", rt / "runtime/ppu")], str(f), f"/Fo{d}\\t.obj", f"/Fe:{d}\\t.exe", "-fuse-ld=lld"], capture_output=True, text=True)
    if r.returncode: sys.exit((r.stdout + r.stderr)[-3000:])
    r = subprocess.run([str(Path(d) / "t.exe")], capture_output=True, text=True); print(r.stdout.strip()); sys.exit(r.returncode)
