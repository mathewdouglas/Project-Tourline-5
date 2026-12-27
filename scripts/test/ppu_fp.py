"""Exactness of the scalar floating point in the rewritten game code
(runtime/ppu/ppu_fp.h, put in by scripts/ppu_opt.py) against the helpers the
lifter writes, bit for bit, NaNs included, with and without the CPU's FMA
instruction. Takes the lifter's text from tools/ppu_lifter.py itself, so a
change there shows. No game data.
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
sys.path.insert(0, str(ROOT / "scripts" / "diag"))
import ppu_opt  # noqa: E402
from clang_env import CLANG, VCVARS  # noqa: E402

RUNTIME = Path(os.environ.get("PS3RECOMP_DIR", ROOT.parent / "ps3recomp-tourline5")).resolve()


def main():
    text = (RUNTIME / "tools/ppu_lifter.py").read_text(encoding="utf-8")
    m = ppu_opt.FPHELP.search(text)
    assert m, "the lifter's helpers are not where ppu_opt.py looks for them"
    old = re.sub(r"\bppu_f(?!ma1\b)", "old_f", m[0])
    line = "_f1 = ppu_fp_single(ppu_fmul(_f2, -_f3)); _f4 = ppu_fp_single(ppu_fmadd_core(_f1, _f2, _f3, 1, 0));\n"
    got = ppu_opt.scalar_fp("x", m[0] + line)
    assert got == '#include "ppu_fp.h"\n_f1 = ppu_fmuls(_f2, -_f3); _f4 = ppu_fmadd_cores(_f1, _f2, _f3, 1, 0);\n', got

    folder = Path(tempfile.mkdtemp(prefix="ppu-fp-", dir=ROOT / "scratch"))
    try:
        src = folder / "ppu_fp.c"
        src.write_text((ROOT / "scripts/test/ppu_fp.c").read_text(encoding="utf-8").replace("/* LIFTER */", old), encoding="utf-8")
        cmd = folder / "build.cmd"
        cmd.write_text('@echo off\nset "PATH=C:\\Program Files (x86)\\Microsoft Visual Studio\\Installer;%PATH%"\n'
                       f'call "{VCVARS}" >nul\n' + "".join(
                           f'"{CLANG}" /nologo /O2 /MD -msse4.1 {flag} /I"{RUNTIME}/runtime/ppu" /Fo"{folder}/{name}.obj" '
                           f'/Fe"{folder}/{name}.exe" "{src}" || exit /b 1\n'
                           for name, flag in (("hw", ""), ("nohw", "-DPPU_VFMA_NO_HW"))))
        subprocess.run(["cmd", "/c", str(cmd)], check=True)
        runs = [(n, subprocess.Popen([str(folder / f"{n}.exe")], stdout=subprocess.PIPE, text=True)) for n in ("hw", "nohw")]
        bad = 0
        for n, p in runs:
            out = p.communicate(timeout=600)[0]
            print(f"{n}: {out}", end="")
            bad |= p.returncode
        if bad:
            raise SystemExit("FAIL")
    finally:
        shutil.rmtree(folder, ignore_errors=True)
    print("[PASS] ppu_fp.h gives the lifter's results")


if __name__ == "__main__":
    main()
