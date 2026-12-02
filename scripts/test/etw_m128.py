"""Synthetic check of scripts/diag/etw_m128.py: a hand-written xperf-style dump with known answers.

Game pid 100: target thread 11 (prio 8), lane 12 (prio 11). CPU 2 is the only CPU checked.
  t=1000  11 switched in on CPU 2
  t=2000  12 preempts 11 on CPU 2 (11 -> Ready, WrPreempted)    -> 11 denied-ready 2000..3000, holder: lane 12
  t=3000  11 back on CPU 2 (12 -> Waiting UserRequest)
  t=4000  11 yields to 12 (Ready, WrYieldExecution)               -> yield-ready 4000..5000, holder lane 12
  t=5000  11 back on CPU 2, 12 waits
  t=6000  11 waits (UserRequest), idle runs
  t=7000  ReadyThread 11 by 12                                     -> wait 6000..7000, unwait-ready 7000..7500
  t=7500  11 back on CPU 2
A sample of 11 at t=1500 has a user stack key whose definition is emitted at t=9000 (after the reference) and an
earlier, different definition of the same key at t=500 (before it) that must NOT be used.
Window 1000..8000.
"""
import json
import shutil
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
TOOL = os.path.join(HERE, '..', 'diag', 'etw_m128.py')
BASE = 0x7FF600000000


def main():
    d = tempfile.mkdtemp(prefix='etwm128-')
    g = 'gt5.exe (100)'; idle = 'Idle (   0)'

    def cs(t, np_, nt, npri, op, ot, opri, ost, rsn, cpu=2):
        return (f' CSwitch, {t}, {np_}, {nt}, {npri}, -1, 0, 0, {op}, {ot}, {opri}, -1, {ost}, {rsn}, Swapable, 0, {cpu}, 0, 0, 0, 0, '
                'Important, Important')
    win = ['BeginHeader', 'EndHeader',
           cs(1000, g, 11, 8, idle, 0, 0, 'Waiting', 'Executive'),
           f' SampledProfile, 1500, {g}, 11, 0x{BASE + 0x1000 + 0x10:016x}, 2, x, x, 1, Unbatched',
           ' StackWalkRef/User, 1500, 11, 2, 0xabc',
           cs(2000, g, 12, 11, g, 11, 8, 'Ready', 'WrPreempted'),
           cs(3000, g, 11, 8, g, 12, 11, 'Waiting', 'UserRequest'),
           cs(4000, g, 12, 11, g, 11, 8, 'Ready', 'WrYieldExecution'),
           cs(5000, g, 11, 8, g, 12, 11, 'Waiting', 'UserRequest'),
           cs(6000, idle, 0, 0, g, 11, 8, 'Waiting', 'UserRequest'),
           f' ReadyThread, 7000, {g}, 12, {g}, 11, Unwait, 1, 2, ',
           cs(7500, g, 11, 8, idle, 0, 0, 'Waiting', 'Executive')]
    defs = ['EndHeader',
            f' StackWalkDef/Delete, 500, 0xabc, 0x{BASE + 0x2000:016x}',
            f' StackWalkDef/Delete, 9000, 0xabc, 0x{BASE + 0x1000 + 0x20:016x}, 0x{BASE + 0x2000 + 4:016x}, 0x00007ff900001000']
    proc = [f'MIN, MAX, Image, 0X0, {g}, 0x{BASE:016x}, 0x{BASE + 0x100000:016x}, 0x0, 0x0, 0x{BASE:016x}, "gt5.exe", ""',
            f'MIN, MAX, Image, 0X0, {g}, 0x00007ff900000000, 0x00007ff900100000, 0x0, 0x0, 0x0, "ntdll.dll", ""']
    mp = [' Preferred load address is 0000000140000000',
          ' 0001:00000000       ?func_00001000@@YAXPEAUppu_context@@@Z 0000000140001000     ppu_recomp_001.cpp.obj',
          ' 0001:00001000       spu_lockline_lock          0000000140002000     ps3recomp_runtime:spu_coherency.c.obj',
          ' 0001:00002000       end_marker                 0000000140003000     x.obj']
    err = ['[hostthread] spurs-lane hosttid=12 wid=4 lane=0']
    files = {}
    for name, lines in (('win.txt', win), ('defs.txt', defs), ('proc.txt', proc), ('gt5.map', mp), ('run.err', err)):
        files[name] = os.path.join(d, name)
        with open(files[name], 'w') as f:
            f.write('\n'.join(lines) + '\n')
    out = os.path.join(d, 'out.json')
    r = subprocess.run([sys.executable, TOOL, files['win.txt'], files['defs.txt'], files['proc.txt'], files['gt5.map'],
                        files['run.err'], '--pid', '100', '--from-us', '1000', '--to-us', '8000', '--cpus', '2',
                        '--target', '11', '--name', '11=sim', '--json', out], capture_output=True, text=True)
    if r.returncode:
        print(r.stdout, r.stderr); sys.exit('tool failed')
    j = json.load(open(out))
    t = next(v for k, v in j['threads'].items() if k.startswith('sim/11'))
    fails = 0

    def check(name, ok):
        nonlocal fails
        print(('PASS ' if ok else 'FAIL ') + name)
        fails += not ok
    check('run time 1000+1000+1000+500 us', abs(t['run_s'] - 0.0035) < 1e-9)
    check('ready split: preempted 1000, yield 1000, unwait 500',
          abs(t['ready_by_cause_s'].get('WrPreempted', 0) - 0.001) < 1e-9 and
          abs(t['ready_by_cause_s'].get('WrYieldExecution', 0) - 0.001) < 1e-9 and
          abs(t['ready_by_cause_s'].get('unwait', 0) - 0.0005) < 1e-9)
    check('wait 1000 us UserRequest', abs(t['waits'].get('Waiting:UserRequest', 0) - 0.001) < 1e-9)
    h = j['holders']
    den = next(v for k, v in h.items() if k.endswith(':denied'))
    yl = next(v for k, v in h.items() if k.endswith(':yield'))
    check('denied-ready holder: lane 12 for 1000 us, idle for the unwait 500 us',
          abs(den['by_thread_s'].get('spurs-lane:w4l0/12', 0) - 0.001) < 1e-9 and abs(den['by_thread_s'].get('idle', 0) - 0.0005) < 1e-9)
    check('holder priority higher while preempted', den['holder_priority_s'].get('higher', 0) >= 0.001 - 1e-9)
    check('yield-ready holder: lane 12', abs(yl['by_thread_s'].get('spurs-lane:w4l0/12', 0) - 0.001) < 1e-9)
    check('stack key resolved to the definition after the reference (inclusive end_marker absent, spu_lockline_lock present)',
          t['inclusive'].get('spu_lockline_lock') == 1 and 'end_marker' not in t['inclusive'])
    check('leaf symbol from the map (func_00001000, ppu-lifted)', t['leaf_fn'].get('func_00001000') == 1 and t['leaf_class'].get('ppu-lifted') == 1)
    shutil.rmtree(d, ignore_errors=True)
    if fails:
        sys.exit(f'{fails} check(s) failed')
    print('etw_m128 synthetic: all PASS')


if __name__ == '__main__':
    main()
