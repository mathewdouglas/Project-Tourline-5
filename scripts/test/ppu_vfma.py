"""Exactness of the PPU AltiVec multiply-add (runtime/ppu/ppu_vfma.h) against
the CPU's own FMA instruction: vmaddfp, vnmsubfp and
the scalar family round once. No game data."""
from pathlib import Path
import os, shutil, subprocess, tempfile
root = Path(__file__).resolve().parents[2]
runtime = Path(os.environ.get('PS3RECOMP_DIR', root.parent / 'ps3recomp-tourline5')).resolve()
folder = Path(tempfile.mkdtemp(prefix='ppu-vfma-', dir=root / 'scratch'))
batch = folder / 'build.cmd'
batch.write_text('@echo off\nset "PATH=C:\\Program Files (x86)\\Microsoft Visual Studio\\Installer;%PATH%"\n'
                 + 'call "C:\\Program Files\\Microsoft Visual Studio\\2022\\Community\\VC\\Auxiliary\\Build\\vcvars64.bat" >nul\n'
                 + ''.join('"C:\\Program Files\\LLVM\\bin\\clang-cl.exe" /nologo /O2 /MD -msse4.1 ' + flag
                           + f'/I"{runtime}/runtime/ppu" /Fo"{folder}/{name}.obj" /Fe"{folder}/{name}.exe" "{root}/scripts/test/ppu_vfma.c" || exit /b 1\n'
                           for name, flag in (('test', ''), ('nohw', '-DPPU_VFMA_NO_HW '))))
try:
    subprocess.run(['cmd', '/c', str(batch)], check=True)
    for name in ('test', 'nohw'):       # with the CPU's instruction, and the way of a CPU without it
        print(name, flush=True); subprocess.run([str(folder / f'{name}.exe')], check=True, timeout=300)
finally:
    shutil.rmtree(folder, ignore_errors=True)
