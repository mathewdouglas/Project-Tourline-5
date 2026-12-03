r"""Checks of the FIFO subchannel histogram (src/gt5p_subhist_core.h, src/gt5p_subhist.cpp, the patched walk copy).

  subhist.py <private build dir, e.g. D:\pt5-subhist145b> [--cand D:\pt5-pgo128\build_pgo_use]

The build's ACTUAL patched cellGcmSys.c.obj and gt5p_subhist.cpp.obj are linked with the candidate's runtime library
(scripts/test/subhist_rt_harness.cpp) and walk a synthetic FIFO through the production walker, with
GCM_SUBCH1_M2MF=1 as GT5 sets it. Per configuration (default, GCM_FIFO_BURST=0, GCM_WALK_FAST=0):
  - guest-visible effects (get, every copy destination, backend calls) identical with the histogram off and on, and
    every NV0039 copy actually done;
  - off: no output; an invalid switch value is refused;
  - on: true headers, declared words, data-less headers, attempted general-body words, words handed to
    gcm_2d_method, rejected burst peeks and copies/bytes exactly as built; nothing on subchannels never used.
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
CLANG = r'C:\Program Files\LLVM\bin\clang-cl.exe'
VCVARS = r'C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat'
RT = os.path.join(ROOT, 'scratch', 'runtime')
REPS = 50


def vcenv():
    r = subprocess.run(f'call "{VCVARS}" >nul && set', shell=True, capture_output=True, text=True)
    e = os.environ.copy()
    for line in r.stdout.splitlines():
        k, _, v = line.partition('=')
        if k:
            e[k] = v
    return e


def last_dump(se):
    lines = [l for l in se.splitlines() if l.startswith('[subhist] unix_ms')]
    if not lines:
        return None
    t = lines[-1].split()[1:]
    d = {}
    i = 0
    while i < len(t):
        k = t[i]
        if k.startswith('h') and k != 'h0':
            d[k] = (int(t[i + 1]), int(t[i + 2])); i += 3
        elif k == 'h0':
            d[k] = (int(t[i + 1]), int(t[i + 2])); i += 3
        else:
            d[k] = float(t[i + 1]) if k == 'unix_ms' else int(t[i + 1]); i += 2
    return d


def expected(burst, fast):
    n = REPS
    e = {'h1.0.0184': (n, 2 * n), 'h1.0.030C': (n, 8 * n), 'h2.0.0184': (n, 0), 'h3.0.0300': (n, 2 * n),
         'h3.1.0304': (n, 3 * n), 'z2': n, 'copies': n, 'bytes': 128 * n, 'wrap': 0,
         'p1': n if (burst and fast) else 0, 'h0': (n, n), 'w0': 0 if fast else n, 'x0': 0}
    for m in (0x184, 0x188) + tuple(range(0x30C, 0x32C, 4)):
        e[f'w1.{m:04X}'] = n; e[f'x1.{m:04X}'] = n
    e['w3.0300'] = n; e['x3.0300'] = n; e['w3.0304'] = 4 * n; e['x3.0304'] = 4 * n
    for s in range(8):
        e.setdefault(f'z{s}', 0)
    for s in range(1, 8):
        e.setdefault(f'p{s}', 0)
    return e


def main():
    pdir = sys.argv[1]
    cand = sys.argv[sys.argv.index('--cand') + 1] if '--cand' in sys.argv else r'D:\pt5-pgo128\build_pgo_use'
    d = tempfile.mkdtemp(prefix='subhist-', dir=os.path.join(ROOT, 'scratch'))
    env = vcenv()
    for k in list(env):
        if k.startswith(('GT5P_', 'RSX_', 'GCM_')):
            del env[k]
    fails = 0

    def check(n, ok):
        nonlocal fails
        print(('PASS ' if ok else 'FAIL ') + n); fails += not ok
    try:
        exe = os.path.join(d, 'shharn.exe')
        inc = [f'-I{os.path.join(ROOT, "src")}', f'-I{RT}\\include', f'-I{RT}\\libs\\video']
        r = subprocess.run([CLANG, '/nologo', '/O2', '-MD', '/EHsc', '-std:c++20', '/D_CRT_SECURE_NO_WARNINGS', *inc,
                            os.path.join(HERE, 'subhist_rt_harness.cpp'), os.path.join(pdir, 'cellGcmSys.c.obj'),
                            os.path.join(pdir, 'gt5p_subhist.cpp.obj'), os.path.join(cand, 'ps3recomp', 'ps3recomp_runtime.lib'),
                            f'/Fe{exe}', f'/Fo{d}\\', '/link', '/INCREMENTAL:NO', '/FORCE:UNRESOLVED', 'ws2_32.lib', 'ole32.lib',
                            'bcrypt.lib', 'shell32.lib', 'user32.lib', 'advapi32.lib', 'winmm.lib', 'gdi32.lib', 'd3d12.lib',
                            'dxgi.lib'], env=env, capture_output=True, text=True)
        if not os.path.exists(exe):
            print(r.stdout[-3000:], r.stderr[-3000:]); sys.exit('harness did not build')

        def run(envs):
            e = dict(env); e.update({'PS3_VERBOSE': '0', 'GCM_SUBCH1_M2MF': '1', 'RSX_COPY_SNAP': '0'}); e.update(envs)
            q = subprocess.run([exe, str(REPS)], env=e, capture_output=True, text=True, timeout=120)
            m = [l for l in q.stdout.splitlines() if l.startswith('EFF')]
            if not m:
                print(f'  harness rc {q.returncode:#x}; stdout {q.stdout[-600:]!r}; stderr {q.stderr[-600:]!r}')
            return q.returncode, (m[0] if m else None), q.stderr
        rc, e0, se = run({'GT5P_SUBHIST': '2'})
        check('invalid switch refused, off', rc == 0 and 'invalid, off' in se and '[subhist] unix_ms' not in se)
        for tag, extra, burst, fast in (('default', {}, True, True), ('GCM_FIFO_BURST=0', {'GCM_FIFO_BURST': '0'}, False, True),
                                        ('GCM_WALK_FAST=0', {'GCM_WALK_FAST': '0'}, True, False)):
            rc0, e0, se0 = run(extra)
            rc1, e1, se1 = run({**extra, 'GT5P_SUBHIST': '1', 'GT5P_SUBHIST_MS': '100'})
            check(f'{tag}: effects identical off/on ({e1})', rc0 == 0 and rc1 == 0 and e0 is not None and e0 == e1)
            check(f'{tag}: walk reached put and every copy was done', e1 is not None and
                  re.search(r'get=(\w+) put=(\w+)', e1).group(1) == re.search(r'get=(\w+) put=(\w+)', e1).group(2)
                  and f'copied={REPS} ' in e1)
            check(f'{tag}: off prints nothing', '[subhist]' not in se0)
            got = last_dump(se1)
            if not got:
                check(f'{tag}: dump present', False); continue
            exp = expected(burst, fast)
            bad = {k: (got.get(k), v) for k, v in exp.items() if got.get(k, 0 if not isinstance(v, tuple) else None) != v}
            extra_keys = sorted(k for k in got if k not in exp and k not in ('unix_ms', 'peek'))
            check(f'{tag}: counts as built (mismatches {bad})', not bad)
            check(f'{tag}: nothing else on subchannels 1-7 ({extra_keys})', not extra_keys)
            check(f"{tag}: burst iterations counted ({got.get('peek')})", (got.get('peek', 0) >= REPS) == (burst and fast))
    finally:
        shutil.rmtree(d, ignore_errors=True)
    if fails:
        sys.exit(f'{fails} check(s) failed')
    print('subhist: all PASS')


if __name__ == '__main__':
    main()
