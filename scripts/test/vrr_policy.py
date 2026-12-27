"""Optional variable refresh / allow tearing presentation (runtime libs/video/rsx_vrr.h).

    python scripts/test/vrr_policy.py            fake COM objects, no GPU: policy, fallbacks, argument parity
    python scripts/test/vrr_policy.py --device   also a few seconds on a real window and D3D12 queue

Compiles the runtime's own header and, cut from rsx_d3d12_backend.c, the code that presents; the sequence shipped
before RSX_VRR is the baseline. PS3RECOMP_DIR names the runtime (default: scratch/runtime, then the
manifest's checkout). S_OK on the device says the API took the call, not that a monitor runs variable refresh.
"""
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'diag'))
from backend_text import backend_text  # noqa: E402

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
    """swap_present, fg_present_extra and both Present sites of the built backend, as C."""
    def func(head):
        assert source.count(head) == 1, head
        k = source.index(head)
        return source[k:source.index('\n}\n', k) + 3]
    first = re.search(r'const UINT first_sync = \(fg_gen > 0(?: \|\| hurry)?\) \? 0u : (?:dl && dl != 3 \? dl_sync\(&s_dl\) : )?\(UINT\)s_psync;\n.*?'
                      r'(fail_test_due\(FAIL_TEST_PRESENT\) \? DXGI_ERROR_DEVICE_HUNG\n\s*: swap_present\(first_sync, fg_gen\);)', source, re.S)
    assert first and len(first[0]) < 800, 'the first Present site changed: update this test'
    resource = func('static void fg_present_resource(ID3D12Resource* src_tex, UINT sync_interval, int fg_gen)\n')
    line = re.findall(r'HRESULT hr = swap_present\(sync_interval, fg_gen\);', resource)
    assert len(line) == 1 and 'FAILED(hr)) { renderer_fail("FG Present", hr)' in resource
    extra = func('static void fg_present_extra(int fg_gen, UINT sync_interval)\n')
    assert len(re.findall(r'fg_present_resource\([^;]*, fg_gen\);', extra)) == 2 == source.count('fg_present_resource(s_fg.'), 'generated frames must carry their count'
    assert 'lpVtbl->Present(' not in source and source.count('swap_present(') == 3, 'a Present outside swap_present'
    assert source.count('CreateSwapChainForHwnd(') == 0 and source.count('rsx_vrr_create_chain(&s_vrr') == 1, 'swap chain creation'
    publish, status = func('static void vrr_publish(int fg_gen)\n'), func('int rsx_d3d12_vrr_status(void)\n{')
    assert 's_vrr.' not in status, 'other threads must not read the presentation state'
    assert source.count('    vrr_publish(0);\n    if (s_vrr.requested)') == 1 and source.count('vrr_publish(') == 3 and source.count('s_vrr_status') == 4
    return (publish + status + func('static HRESULT swap_present(UINT sync, int fg_gen)\n') + extra +
            'static HRESULT first_present(int fg_gen) { const UINT first_sync = (fg_gen > 0) ? 0u : (UINT)s_psync;   /* no display lock with VRR */ return ' + first[1] + ' }\n'
            'static HRESULT resource_present(UINT sync_interval, int fg_gen) { ' + line[0] + ' return hr; }\n')


def main():
    rt = runtime()
    with tempfile.TemporaryDirectory(prefix='vrr-') as tmp:
        tmp = Path(tmp)
        source = backend_text(rt)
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
