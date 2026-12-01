"""Optional variable refresh / allow tearing presentation (runtime libs/video/rsx_vrr.h).

    python scripts/test/vrr_policy.py            fake COM objects, no GPU: policy, fallbacks, argument parity
    python scripts/test/vrr_policy.py --device   also a few seconds on a real window and D3D12 queue

Compiles the runtime's own header. The baseline Present sequence (first interval, generated frames) is cut from
rsx_d3d12_backend.c, not written again here. PS3RECOMP_DIR names the runtime (default: scratch/runtime, then the
manifest's checkout). S_OK on the device says the API took the call, not that a monitor runs variable refresh.
"""
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
HERE = ROOT / 'scripts/test'
VCVARS = r'C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat'
CLANG = r'C:\Program Files\LLVM\bin\clang-cl.exe'


def runtime():
    for d in (os.environ.get('PS3RECOMP_DIR'), ROOT / 'scratch/runtime', ROOT.parent / 'ps3recomp-tourline5'):
        if d and (Path(d) / 'libs/video/rsx_vrr.h').is_file():
            return Path(d)
    sys.exit('no runtime with libs/video/rsx_vrr.h (PS3RECOMP_DIR)')


def backend_cut(source):
    """The shipped first-Present interval and fg_present_extra, as C."""
    first = re.search(r'const UINT first_sync = \((fg_gen > 0\)) \? 0u : \(UINT\)s_psync;', source)
    assert first, 'the first Present interval changed: update this test'
    i = source.index('static void fg_present_extra(int fg_gen, UINT sync_interval)\n')
    body = source[i:source.index('\n}\n', i) + 3]
    assert body.count('fg_present_resource(') == 2 and source.count('lpVtbl->Present(') == 2, 'Present sites changed'
    return ('static UINT shipped_first_sync(int fg_gen) { ' + first[0] + ' return first_sync; }\n' + body)


def main():
    rt = runtime()
    with tempfile.TemporaryDirectory(prefix='vrr-') as tmp:
        tmp = Path(tmp)
        source = (rt / 'libs/video/rsx_d3d12_backend.c').read_text(encoding='utf-8', errors='replace')
        (tmp / 'gen_backend.inc').write_text(backend_cut(source))
        names = ['vrr_policy'] + (['vrr_device'] if '--device' in sys.argv[1:] else [])
        bat = ['@echo off', r'set "PATH=C:\Program Files (x86)\Microsoft Visual Studio\Installer;%PATH%"',
               f'call "{VCVARS}" >nul || exit /b 1']
        for n in names:
            bat.append(f'"{CLANG}" /nologo /TC /O2 /W3 -Wno-unused-function -D_CRT_SECURE_NO_WARNINGS -I"{tmp}" -I"{rt / "libs/video"}" '
                       f'"{HERE / (n + ".c")}" /Fo"{tmp / n}.obj" /Fe"{tmp / n}.exe" || exit /b 1')
        (tmp / 'b.bat').write_text('\r\n'.join(bat) + '\r\n')
        b = subprocess.run(['cmd', '/c', str(tmp / 'b.bat')], capture_output=True, text=True)
        if b.returncode:
            sys.exit(b.stdout + b.stderr)
        warnings = (b.stdout + b.stderr).strip()
        if warnings:
            print(warnings)
        for n in names:
            env = {k: v for k, v in os.environ.items() if k != 'RSX_VRR'}
            r = subprocess.run([str(tmp / f'{n}.exe')], capture_output=True, text=True, env=env, timeout=40)
            print(r.stdout, end='')
            if r.returncode:
                sys.exit(f'{n} failed ({r.returncode}) {r.stderr}')


if __name__ == '__main__':
    main()
