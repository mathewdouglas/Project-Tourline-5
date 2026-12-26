"""Offline test of the pairing behind the per-object motion vectors (rsx_mv_pair.h in the runtime).

    .venv\\Scripts\\python scripts/test/mv_pair.py [recording [n]]

A recording comes from RSX_MV_DUMP=<file> in a race; n lists the first n pictures with a part that is still off.
"""
import os, pathlib, subprocess, sys, tempfile
ROOT = pathlib.Path(__file__).resolve().parents[2]
RT = pathlib.Path(os.environ.get("PS3RECOMP_DIR") or ROOT.parent / "ps3recomp-tourline5")
clang = next((p for p in (r"C:\Program Files\LLVM\bin\clang.exe", "clang") if p == "clang" or os.path.exists(p)))
with tempfile.TemporaryDirectory() as d:
    exe = os.path.join(d, "mv_pair.exe")
    subprocess.run([clang, "-O2", "-Wall", "-Wno-unused-function", "-D_CRT_SECURE_NO_WARNINGS", "-I", str(RT / "libs/video"),
                    str(ROOT / "scripts/test/mv_pair.c"), "-o", exe], check=True)
    sys.exit(subprocess.run([exe, *sys.argv[1:]]).returncode)
