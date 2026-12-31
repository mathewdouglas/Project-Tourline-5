"""Offline test of the list of depth surfaces (rsx_depth_list.h in the runtime; RSX_ZS_LIVE).

    .venv\\Scripts\\python scripts/test/depth_list.py
"""
import os, pathlib, subprocess, sys, tempfile
ROOT = pathlib.Path(__file__).resolve().parents[2]
RT = pathlib.Path(os.environ.get("PS3RECOMP_DIR") or ROOT.parent / "ps3recomp-tourline5")
clang = next((p for p in (r"C:\Program Files\LLVM\bin\clang.exe", "clang") if p == "clang" or os.path.exists(p)))
with tempfile.TemporaryDirectory() as d:
    exe = os.path.join(d, "depth_list.exe")
    subprocess.run([clang, "-O2", "-Wall", "-Wno-unused-function", "-D_CRT_SECURE_NO_WARNINGS", "-I", str(RT / "libs/video"),
                    str(ROOT / "scripts/test/depth_list.c"), "-o", exe], check=True)
    sys.exit(subprocess.run([exe, *sys.argv[1:]]).returncode)
