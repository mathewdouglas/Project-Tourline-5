"""clang-cl and the Visual Studio environment, for tests that compile a small program."""
import os
import subprocess

CLANG = r'C:\Program Files\LLVM\bin\clang-cl.exe'
VCVARS = r'C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat'


def find_clang_cl():
    """The installed clang-cl, else the one on PATH."""
    return CLANG if os.path.exists(CLANG) else 'clang-cl'


def env_vc():
    r = subprocess.run(f'call "{VCVARS}" >nul && set', shell=True, capture_output=True, text=True)
    e = {}
    for line in r.stdout.splitlines():
        k, _, v = line.partition('=')
        if k:
            e[k] = v
    return e
