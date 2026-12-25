"""GT5P_AUDIO_FAST_CHECK (src/gt5p_spu_audio_math.h): same bits as the check of every operand, and its speed.

Builds audio_fast_check.c with the switch at 0 and 1, with and without the extended range (02.11, 01.04)."""
import os, re, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

root = Path(__file__).resolve().parents[2]
runtime = Path(os.environ.get("PS3RECOMP_DIR", root.parent / "ps3recomp-tourline5"))
VC = ('@echo off\nset "PATH=C:\\Program Files (x86)\\Microsoft Visual Studio\\Installer;%PATH%"\n'
      'call "C:\\Program Files\\Microsoft Visual Studio\\2022\\Community\\VC\\Auxiliary\\Build\\vcvars64.bat" >nul\n')


def build(folder, isa, rng, fast):
    name = f"{'fma' if isa else 'sse'}-r{rng}-f{fast}"
    cmd = folder / f"{name}.cmd"
    cmd.write_text(VC + f'"C:/Program Files/LLVM/bin/clang-cl.exe" /nologo /O2 /MD /D_CRT_SECURE_NO_WARNINGS /DSPU_LS_NO_PROBES '
                   f'-msse4.1 {isa} /DGT5P_AUDIO_EXTENDED_RANGE_BUILD={rng} /DGT5P_AUDIO_FAST_CHECK={fast} '
                   f'/I"{runtime}/runtime/spu" /I"{root}/src" /Fo"{folder}/{name}.obj" /Fe"{folder}/{name}.exe" '
                   f'"{root}/scripts/test/audio_fast_check.c"\n')
    subprocess.run(["cmd", "/c", str(cmd)], check=True, stdout=subprocess.DEVNULL)
    return folder / f"{name}.exe"


with tempfile.TemporaryDirectory(prefix="audio-fast-", dir=root / "scratch") as d:
    d = Path(d); bad = 0
    keys = [(isa, rng, fast) for isa in ("", "-mfma") for rng in (0, 1) for fast in (0, 1)]
    with ThreadPoolExecutor(4) as pool:
        exes = dict(zip(keys, pool.map(lambda k: build(d, *k), keys)))
    for isa in ("", "-mfma"):
        for rng in (0, 1):
            out = [subprocess.run([str(exes[isa, rng, fast])], check=True, capture_output=True, text=True, timeout=120).stdout
                   for fast in (0, 1)]
            h = [re.search(r"hash (\w+)", o)[1] for o in out]
            t = [float(re.search(r"time ([\d.]+)", o)[1]) for o in out]
            same = h[0] == h[1]; bad += not same
            print(f"{'FMA' if isa else 'SSE'} {'extended range' if rng else 'zero only     '}: "
                  f"{'same bits' if same else 'DIFFERENT'}; {t[0]:.2f} -> {t[1]:.2f} ns an operation")
sys.exit(1 if bad else 0)
