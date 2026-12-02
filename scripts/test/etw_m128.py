"""Synthetic checks of scripts/diag/etw_m128.py: a tiny PE with .pdata, a map, and hand-written xperf-style dumps.

Image (rva): func_A [0x1000,0x1100) with two names (func_A, alias_A); func_B [0x1100,0x1200); gap 0x1200-0x1300 with
a map symbol leaf_C but no .pdata (no-unwind); [0x1300,0x1400) .pdata with no map symbol (unnamed); [0x1400,0x1480)
a chained fragment whose primary entry is func_B.
Checks: refusal on a stale map / trace image timestamp / image size; leaf IP vs return-address boundary (a return
address equal to func_A's end is charged to func_A, a leaf IP there to func_B); no-unwind not charged to leaf_C;
unnamed range; chained fragment; aliases kept; first-frame mismatch not scored; log-order stack keys (a definition
logged after the event time but before the reference is not used), a reused key, two keys for one event (ambiguous),
a key never defined (unresolved); host id reused in the log (last binding, earlier one reported); state and occupancy
conservation; holders and their priority.
"""
import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
TOOL = os.path.join(HERE, '..', 'diag', 'etw_m128.py')
BASE = 0x7FF600000000
NTDLL = 0x7FF900001000
TS = 0x6B0F9DBC
SIZE = 0x20000


def build_pe(path, ts=TS, size=SIZE):
    raw = bytearray(0x10000)               # section raw data, rva 0x1000..0x11000
    def put(rva, b):
        raw[rva - 0x1000: rva - 0x1000 + len(b)] = b
    unw_plain = 0x9000; unw_chain = 0x9010
    put(unw_plain, bytes([1, 0, 0, 0]))
    put(unw_chain, bytes([1 | (4 << 3), 0, 0, 0]) + struct.pack('<III', 0x1100, 0x1200, unw_plain))
    pdata = [(0x1000, 0x1100, unw_plain), (0x1100, 0x1200, unw_plain), (0x1300, 0x1400, unw_plain), (0x1400, 0x1480, unw_chain)]
    put(0x8000, b''.join(struct.pack('<III', *e) for e in pdata))
    hdr = bytearray(0x400)
    struct.pack_into('<I', hdr, 0x3C, 0x80)
    hdr[0x80:0x84] = b'PE\0\0'
    struct.pack_into('<HHIIIHH', hdr, 0x84, 0x8664, 1, ts, 0, 0, 240, 0x22)
    opt = 0x98
    struct.pack_into('<H', hdr, opt, 0x20B)
    struct.pack_into('<Q', hdr, opt + 24, 0x140000000)
    struct.pack_into('<I', hdr, opt + 56, size)
    struct.pack_into('<I', hdr, opt + 108, 16)
    struct.pack_into('<II', hdr, opt + 112 + 3 * 8, 0x8000, 12 * len(pdata))
    struct.pack_into('<8sIIII', hdr, opt + 240, b'.text', 0x10000, 0x1000, 0x10000, 0x400)
    with open(path, 'wb') as f:
        f.write(bytes(hdr) + bytes(raw))


def main():
    d = tempfile.mkdtemp(prefix='etwm128-')
    try:
        run(d)
    finally:
        shutil.rmtree(d, ignore_errors=True)


def run(d):
    g = 'gt5.exe (100)'; idle = 'Idle (   0)'

    def cs(t, np_, nt, npri, op, ot, opri, ost, rsn, cpu=2):
        return (f' CSwitch, {t}, {np_}, {nt}, {npri}, -1, 0, 0, {op}, {ot}, {opri}, -1, {ost}, {rsn}, Swapable, 0, {cpu}, 0, 0, 0, 0, '
                'Important, Important')

    def sp(t, tid, ip, frames):
        out = [f' SampledProfile, {t}, {g}, {tid}, 0x{ip:016x}, 2, x, x, 1, Unbatched']
        out += [f' Stack, {t}, {tid}, {i + 1}, 0x{x:016x}, m!x' for i, x in enumerate(frames)]
        return out
    win = ['BeginHeader', 'EndHeader',
           cs(1000, g, 11, 8, idle, 0, 0, 'Waiting', 'Executive'),
           cs(2000, g, 12, 11, g, 11, 8, 'Ready', 'WrPreempted'),
           cs(3000, g, 11, 8, g, 12, 11, 'Waiting', 'UserRequest'),
           cs(4000, g, 12, 11, g, 11, 8, 'Ready', 'WrYieldExecution'),
           cs(5000, g, 11, 8, g, 12, 11, 'Waiting', 'UserRequest'),
           cs(6000, idle, 0, 0, g, 11, 8, 'Waiting', 'UserRequest'),
           f' ReadyThread, 7000, {g}, 12, {g}, 11, Unwait, 1, 2, ',
           cs(7500, g, 11, 8, idle, 0, 0, 'Waiting', 'Executive')]
    samp = ['EndHeader']
    samp += sp(1500, 11, BASE + 0x1100, [BASE + 0x1100, BASE + 0x1100, NTDLL])    # leaf func_B, caller ret -> func_A
    samp += sp(1600, 11, BASE + 0x1250, [BASE + 0x1250, NTDLL])                     # no-unwind
    samp += sp(1700, 11, BASE + 0x1350, [BASE + 0x1350, NTDLL])                     # unnamed
    samp += sp(1800, 11, BASE + 0x1420, [BASE + 0x1420, NTDLL])                     # chained -> func_B
    samp += sp(1900, 11, BASE + 0x1050, [BASE + 0x1060, NTDLL])                     # first frame != IP
    old = f'0x{BASE + 0x1250:016x}'
    new = f'0x{BASE + 0x1050:016x}, 0x{BASE + 0x1180:016x}, 0x{NTDLL:016x}'
    defs = ['EndHeader',
            f' StackWalkDef/Delete, 3050, 0xa1, {old}',          # after the event time, before the reference: not used
            ' StackWalkRef/User, 3000, 11, 2, 0xa1',
            f' StackWalkDef/Delete, 3100, 0xa1, {new}',
            ' StackWalkRef/User, 5000, 11, 2, 0xa1',              # reused key ...
            ' StackWalkRef/User, 5000, 11, 2, 0xa2',              # ... and a second key for the same event: ambiguous
            f' StackWalkDef/Delete, 5100, 0xa1, {new}',
            f' StackWalkDef/Delete, 5100, 0xa2, {new}',
            ' StackWalkRef/User, 7500, 11, 2, 0xa9']              # never defined: unresolved
    proc = [f'MIN, MAX, Image, 0X0, {g}, 0x{BASE:016x}, 0x{BASE + SIZE:016x}, 0x0, 0x{TS:08x}, 0x{BASE:016x}, "gt5.exe", ""',
            f'MIN, MAX, Image, 0X0, {g}, 0x00007ff900000000, 0x00007ff900100000, 0x0, 0x0, 0x0, "ntdll.dll", ""',
            f'MIN, MAX, Thread, 0X0, {g}, 11, 0, 0', f'MIN, MAX, Thread, 0X0, {g}, 12, 0, 0']
    mp = [' gt5', f' Timestamp is {TS:08x} (x)', ' Preferred load address is 0000000140000000',
          ' 0001:00000000       ?func_A@@YAXPEAUppu_context@@@Z 0000000140001000     ppu_recomp_001.cpp.obj',
          ' 0001:00000000       alias_A                    0000000140001000     ppu_recomp_001.cpp.obj',
          ' 0001:00000100       func_B                     0000000140001100     ps3recomp_runtime:spu_coherency.c.obj',
          ' 0001:00000200       leaf_C                     0000000140001200     ps3recomp_runtime:spu_coherency.c.obj']
    err = ['[hostthread] spurs-jc hosttid=11', '[SYS] sys_ppu_thread_create tid=29 name="sim" entry=0x0 arg=0x0 stack=0x1 at 0x0 prio=2240',
           '[THREAD 29] host thread started, entry=0x0 hosttid=11', '[hostthread] spurs-lane hosttid=12 wid=4 lane=0']
    stats = ['Number of Processors : 4', 'Total # Lost Buffers : 0', 'Total # Lost Events  : 0']
    f = {}
    for name, lines in (('win.txt', win), ('samp.txt', samp), ('defs.txt', defs), ('proc.txt', proc), ('gt5.map', mp),
                        ('run.err', err), ('stats.txt', stats)):
        f[name] = os.path.join(d, name)
        with open(f[name], 'w') as h:
            h.write('\n'.join(lines) + '\n')
    f['exe'] = os.path.join(d, 'gt5.exe'); build_pe(f['exe'])
    fails = 0

    def check(name, ok):
        nonlocal fails
        print(('PASS ' if ok else 'FAIL ') + name)
        fails += not ok

    def tool(exe=None, mapf=None, extra=()):
        out = os.path.join(d, 'out.json')
        if os.path.exists(out):
            os.remove(out)
        r = subprocess.run([sys.executable, TOOL, f['win.txt'], f['samp.txt'], f['defs.txt'], f['proc.txt'], f['stats.txt'],
                            exe or f['exe'], mapf or f['gt5.map'], f['run.err'], '--pid', '100', '--from-us', '1000',
                            '--to-us', '8000', '--cpus', '2', '--target', '11', '--json', out, *extra],
                           capture_output=True, text=True)
        return r, (json.load(open(out)) if os.path.exists(out) else None)

    # refusals
    stale = os.path.join(d, 'stale.map')
    with open(stale, 'w') as h:
        h.write('\n'.join(mp).replace(f'{TS:08x}', f'{TS + 1:08x}', 1) + '\n')
    r, _ = tool(mapf=stale)
    check('stale map refused', r.returncode != 0 and 'map timestamp' in (r.stderr + r.stdout))
    other = os.path.join(d, 'other.exe'); build_pe(other, ts=TS + 2)
    r, _ = tool(exe=other)
    check('exe not matching map/trace refused', r.returncode != 0 and 'refusing' in (r.stderr + r.stdout))
    small = os.path.join(d, 'small.exe'); build_pe(small, size=SIZE - 0x1000)
    r, _ = tool(exe=small)
    check('image size mismatch refused', r.returncode != 0 and 'SizeOfImage' in (r.stderr + r.stdout))

    r, j = tool()
    if r.returncode or not j:
        print(r.stdout, r.stderr); sys.exit('tool failed')
    t = next(v for k, v in j['threads'].items() if k.startswith('sim'))
    check('leaf IP at func_B start -> func_B; chained fragment -> func_B', t['leaf_fn'].get('func_B') == 2)
    check('aliases kept at one address', t['leaf_fn'].get('func_A|alias_A') == 1)
    check('no-unwind leaf not charged to the preceding symbol', t['leaf_fn'].get('no-unwind') == 1 and 'leaf_C' not in t['leaf_fn'])
    check('range without a map symbol is unnamed', t['leaf_fn'].get('unnamed@1300') == 1)
    check('return address at func_A end charged to func_A', t['inclusive'].get('func_A|alias_A') == 1)
    check('first frame != sampled IP not scored', t['sample_quality'].get('stack: first frame != sampled IP (not scored)') == 1)
    sites = j['sites'][next(iter(j['sites']))]
    check('log-order key: definition logged before the reference not used',
          sites.get('after preemption', {}).get('func_B <- func_A|alias_A') == 1)
    sr = j['checks']['stack_refs']['resolution_for_sites']
    check('two keys for one event: ambiguous, not used', sr.get('ambiguous U') == 1 and
          sites.get('after yield', {}).get('stack ambiguous/unresolved') == 1)
    check('key never defined: unresolved', sr.get('no definition after reference U') == 1)
    idn = j['identity'].get('11', {})
    check('host id reused in the log: last binding, earlier reported',
          idn.get('name') == 'sim' and idn.get('guest_tid') == 29 and idn.get('earlier_bindings') == ['spurs-jc@line1'])
    check('run 1000+1000+1000+500 us; ready split; wait 1000',
          abs(t['run_s'] - 0.0035) < 1e-9 and abs(t['ready_preempted_s'] - 0.001) < 1e-9 and
          abs(t['ready_own_yield_s'] - 0.001) < 1e-9 and abs(t['ready_after_wake_s'] - 0.0005) < 1e-9 and
          abs(t['waits'].get('Waiting:UserRequest', 0) - 0.001) < 1e-9)
    check('state and occupancy conservation', j['checks']['state_conservation_failures'] == 0 and
          j['checks']['occupancy_conservation_failures'] == 0)
    den = next(v for k, v in j['holders'].items() if k.endswith(':denied'))
    check('denied holders: lane 1000 us (higher priority), idle 500 us',
          abs(den['by_thread_s'].get('spurs-lane:w4l0/12', 0) - 0.001) < 1e-9 and abs(den['by_thread_s'].get('idle', 0) - 0.0005) < 1e-9
          and den['holder_priority_s'].get('higher', 0) >= 0.001 - 1e-9)
    if fails:
        sys.exit(f'{fails} check(s) failed')
    print('etw_m128 synthetic: all PASS')


if __name__ == '__main__':
    main()
