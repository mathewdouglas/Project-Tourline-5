"""The memory of kept car parts (GT5P_CAR_KEEP, src/gt5p_native_carstore.h): never given away while somebody draws from it.

Builds car_keep_store.c and runs it for 10 s each with 16 and 48 MB, so that parts are given away all the time."""
import os, subprocess, sys, tempfile
from pathlib import Path

root = Path(__file__).resolve().parents[2]
runtime = Path(os.environ.get("PS3RECOMP_DIR", root.parent / "ps3recomp-tourline5"))
VC = ('@echo off\nset "PATH=C:\\Program Files (x86)\\Microsoft Visual Studio\\Installer;%PATH%"\n'
      'call "C:\\Program Files\\Microsoft Visual Studio\\2022\\Community\\VC\\Auxiliary\\Build\\vcvars64.bat" >nul\n')

with tempfile.TemporaryDirectory(prefix="car-keep-", dir=root / "scratch") as d:
    d = Path(d); cmd = d / "b.cmd"
    cmd.write_text(VC + f'"C:/Program Files/LLVM/bin/clang-cl.exe" /nologo /O2 /MD /D_CRT_SECURE_NO_WARNINGS -msse4.1 /I"{runtime}/runtime/spu" '
                   f'/I"{root}/src" /Fo"{d}/t.obj" /Fe"{d}/t.exe" "{root}/scripts/test/car_keep_store.c"\n')
    subprocess.run(["cmd", "/c", str(cmd)], check=True, stdout=subprocess.DEVNULL, stdin=subprocess.DEVNULL)
    bad = 0
    for mb in ("16", "48"):
        r = subprocess.run([str(d / "t.exe")], env={**os.environ, "GT5P_CAR_KEEP_MB": mb}, capture_output=True, text=True, timeout=60)
        print(r.stdout.strip() or f"exit {r.returncode}"); bad |= r.returncode != 0
sys.exit(1 if bad else 0)
