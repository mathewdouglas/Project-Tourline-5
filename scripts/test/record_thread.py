"""Offline test of RSX_RECORD_THREAD (rsx_record_thread.h in the runtime): calls through the queue reach the list as
direct ones do. A made-up list for every method, then a real one on Windows' software renderer.

    .venv\\Scripts\\python scripts/test/record_thread.py [hw]      hw: on the graphics card
"""
import os, pathlib, subprocess, sys, tempfile
ROOT = pathlib.Path(__file__).resolve().parents[2]
RT = pathlib.Path(os.environ.get("PS3RECOMP_DIR") or ROOT.parent / "ps3recomp-tourline5")
clang = next((p for p in (r"C:\Program Files\LLVM\bin\clang.exe", "clang") if p == "clang" or os.path.exists(p)))
with tempfile.TemporaryDirectory() as d:
    exe = os.path.join(d, "record_thread.exe")
    subprocess.run([clang, "-O2", "-Wall", "-Wno-unused-function", "-Wno-missing-braces", "-Wno-incompatible-pointer-types", "-D_CRT_SECURE_NO_WARNINGS",
                    "-I", str(RT / "libs/video"), str(ROOT / "scripts/test/record_thread.c"), "-o", exe,
                    "-ld3d12", "-ldxgi", "-ld3dcompiler", "-ldxguid"], check=True)
    sys.exit(subprocess.run([exe, *sys.argv[1:]]).returncode)
