r"""Checks of the fragment-constant patch observer (src/gt5p_fkobs_core.h, src/gt5p_fkobs.cpp, the patched copies).

  fkobs.py <private build dir, e.g. D:\pt5-fkobs146b> [--cand D:\pt5-pgo128\build_pgo_use]

1. scripts/test/fkobs_core.cpp: every counter of the core on synthetic memory and a synthetic fragment program
   (slots, first/same/different values, no-op stores, a foreign writer, unread overwrites, draws consuming pending
   words, misaligned and wide transfers, a failed parse, per-interval distinct counts).
2. The build's ACTUAL patched cellGcmSys.c.obj and gt5p_fkobs.cpp.obj linked with the candidate runtime library
   (scripts/test/fkobs_rt_harness.cpp) walk a synthetic NV3062 + NV308A FIFO through the production walker, per
   configuration (default, GCM_FIFO_BURST=0, GCM_WALK_FAST=0):
   - guest-visible effects (get, the destination bytes) identical with the observer off and on;
   - off: no output; an invalid switch value is refused;
   - on: the inline-write counters equal an independent simulation of the same stream (no draws in this harness,
     so the draw hook is covered by part 1 only).
"""
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
CLANG = r'C:\Program Files\LLVM\bin\clang-cl.exe'
VCVARS = r'C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat'
RT = os.path.join(ROOT, 'scratch', 'runtime')
REPS = 48


def vcenv():
    r = subprocess.run(f'call "{VCVARS}" >nul && set', shell=True, capture_output=True, text=True)
    e = os.environ.copy()
    for line in r.stdout.splitlines():
        k, _, v = line.partition('=')
        if k:
            e[k] = v
    return e


def last_dump(se):
    lines = [l for l in se.splitlines() if l.startswith('[fkobs] unix_ms')]
    if not lines:
        return None
    t = lines[-1].split()[1:]
    return {t[i]: float(t[i + 1]) if t[i] == 'unix_ms' else int(t[i + 1]) for i in range(0, len(t), 2)}


def simulate(reps):
    mem, last = {}, {}
    c = dict.fromkeys(('w_total', 'w_main', 'w_noop', 'w_first', 'w_same', 'w_diff', 'w_unread', 't_total',
                       'w_noslot'), 0)
    spans = set()
    for r in range(reps):
        v = r // 8
        c['t_total'] += 1
        for i in range(4):
            at = 0x30300000 + (r % 4) * 16 + 4 * i
            m = mem.get(at, 0)
            c['w_total'] += 1; c['w_main'] += 1; c['w_noslot'] += 1
            c['w_noop'] += m == v
            if at in last:
                c['w_same' if last[at] == v else 'w_diff'] += 1
                c['w_unread'] += 1                       # no draw ever reads in this harness
            else:
                c['w_first'] += 1
            last[at] = v; mem[at] = v; spans.add(at >> 4)
    c.update(spans_w=len(spans), w_local=0, w_foreign=0, w_noop_read=0, w_slot=0, t_misalign=0, t_wide=0,
             t_base_prog=0, spans_w_slot=0, d_total=0, ovf_span=0, ovf_prog=0, ovf_base=0, x_thread=0)
    return c


def main():
    pdir = sys.argv[1]
    cand = sys.argv[sys.argv.index('--cand') + 1] if '--cand' in sys.argv else r'D:\pt5-pgo128\build_pgo_use'
    d = tempfile.mkdtemp(prefix='fkobs-', dir=os.path.join(ROOT, 'scratch'))
    env = vcenv()
    for k in list(env):
        if k.startswith(('GT5P_', 'RSX_', 'GCM_')):
            del env[k]
    fails = 0

    def check(n, ok):
        nonlocal fails
        print(('PASS ' if ok else 'FAIL ') + n); fails += not ok
    try:
        core = os.path.join(d, 'fkcore.exe')
        r = subprocess.run([CLANG, '/nologo', '/O2', '-MD', f'-I{os.path.join(ROOT, "src")}',
                            os.path.join(HERE, 'fkobs_core.cpp'), f'/Fe{core}', f'/Fo{d}\\'], env=env,
                           capture_output=True, text=True)
        if not os.path.exists(core):
            print(r.stdout[-3000:], r.stderr[-3000:]); sys.exit('core test did not build')
        q = subprocess.run([core], capture_output=True, text=True, timeout=60)
        print(q.stdout.rstrip())
        check('core counters exact', q.returncode == 0 and 'all PASS' in q.stdout)

        exe = os.path.join(d, 'fkharn.exe')
        inc = [f'-I{os.path.join(ROOT, "src")}', f'-I{RT}\\include', f'-I{RT}\\libs\\video']
        r = subprocess.run([CLANG, '/nologo', '/O2', '-MD', '/EHsc', '-std:c++20', '/D_CRT_SECURE_NO_WARNINGS', *inc,
                            os.path.join(HERE, 'fkobs_rt_harness.cpp'), os.path.join(pdir, 'cellGcmSys.c.obj'),
                            os.path.join(pdir, 'gt5p_fkobs.cpp.obj'), os.path.join(cand, 'ps3recomp', 'ps3recomp_runtime.lib'),
                            f'/Fe{exe}', f'/Fo{d}\\', '/link', '/INCREMENTAL:NO', '/FORCE:UNRESOLVED', 'ws2_32.lib', 'ole32.lib',
                            'bcrypt.lib', 'shell32.lib', 'user32.lib', 'advapi32.lib', 'winmm.lib', 'gdi32.lib', 'd3d12.lib',
                            'dxgi.lib'], env=env, capture_output=True, text=True)
        if not os.path.exists(exe):
            print(r.stdout[-3000:], r.stderr[-3000:]); sys.exit('harness did not build')

        def run(envs):
            e = dict(env); e.update({'PS3_VERBOSE': '0'}); e.update(envs)
            q = subprocess.run([exe, str(REPS)], env=e, capture_output=True, text=True, timeout=120)
            m = [l for l in q.stdout.splitlines() if l.startswith('EFF')]
            if not m:
                print(f'  harness rc {q.returncode:#x}; stdout {q.stdout[-600:]!r}; stderr {q.stderr[-600:]!r}')
            return q.returncode, (m[0] if m else None), q.stderr
        rc, _, se = run({'GT5P_FKOBS': '2'})
        check('invalid switch refused, off', rc == 0 and 'invalid, off' in se and '[fkobs] unix_ms' not in se)
        exp = simulate(REPS)
        for tag, extra in (('default', {}), ('GCM_FIFO_BURST=0', {'GCM_FIFO_BURST': '0'}),
                           ('GCM_WALK_FAST=0', {'GCM_WALK_FAST': '0'})):
            rc0, e0, se0 = run(extra)
            rc1, e1, se1 = run({**extra, 'GT5P_FKOBS': '1', 'GT5P_FKOBS_MS': '100'})
            check(f'{tag}: effects identical off/on ({e1})', rc0 == 0 and rc1 == 0 and e0 is not None and e0 == e1)
            check(f'{tag}: walk reached put', e1 is not None and e1.split()[1][4:] == e1.split()[2][4:])
            check(f'{tag}: off prints nothing', '[fkobs' not in se0)
            got = last_dump(se1)
            if not got:
                check(f'{tag}: dump present', False); continue
            bad = {k: (got.get(k), v) for k, v in exp.items() if got.get(k) != v}
            check(f'{tag}: inline counters equal the simulation (mismatches {bad})', not bad)
            check(f'{tag}: no dump error', '[fkobs-error]' not in se1)
    finally:
        shutil.rmtree(d, ignore_errors=True)
    if fails:
        sys.exit(f'{fails} check(s) failed')
    print('fkobs: all PASS')


if __name__ == '__main__':
    main()
