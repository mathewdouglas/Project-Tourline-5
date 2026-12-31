"""Offline test of the depth made from the same row as w (rsx_depth_exact.h in the runtime, RSX_DEPTH_EXACT).

    .venv\\Scripts\\python scripts/test/depth_exact.py [vp_<hash>.bin ...]

With files (written by a run with RSX_FP_CATALOG=<folder>) it lists which vertex programs take part, and why others do not.
"""
import glob, os, pathlib, subprocess, sys, tempfile
ROOT = pathlib.Path(__file__).resolve().parents[2]
RT = pathlib.Path(os.environ.get("PS3RECOMP_DIR") or ROOT.parent / "ps3recomp-tourline5")
clang = next((p for p in (r"C:\Program Files\LLVM\bin\clang.exe", "clang") if p == "clang" or os.path.exists(p)))
with tempfile.TemporaryDirectory() as d:
    exe = os.path.join(d, "depth_exact.exe")
    subprocess.run([clang, "-O2", "-Wall", "-Wno-unused-function", "-D_CRT_SECURE_NO_WARNINGS", "-I", str(RT / "libs/video"),
                    str(ROOT / "scripts/test/depth_exact.c"), "-o", exe], check=True)
    sys.exit(subprocess.run([exe, *[f for a in sys.argv[1:] for f in glob.glob(a)]]).returncode)
