r"""Checks of scripts/diag/walkacct_read.py on synthetic runs: a valid run passes; each failure mode exits 1 naming it.

  walkacct_read.py            (no arguments; writes and removes a temporary folder under scratch/)
"""
import json
import os
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
READER = os.path.join(ROOT, 'scripts', 'diag', 'walkacct_read.py')
CATS = ('residual', 'draw_ix', 'draw_arr', 'draw_imm', 'clear', 'state', 'tex', 'frame', 'lock', 'flip', 'tail',
        'm_xconst', 'm_xprog', 'm_draw', 'm_vtxarr', 'm_vtximm', 'm_tex', 'm_frag', 'm_surf', 'm_sync', 'm_report',
        'm_subch', 'm_state')
T0 = 1_800_000_000_000.0
RATE = 3_000_000.0                 # ticks per ms


def write(d, tag, mutate=None):
    dumps, frames = [], []
    for k in range(31):            # one dump a second, walk 10 ms per 20 ms frame
        u = T0 + 1000 * k
        walk = int(k * 500 * RATE)
        c = {x: (0, 0) for x in CATS}
        c['residual'] = (walk // 2, 50 * k); c['draw_ix'] = (walk // 4, 1000 * k); c['m_state'] = (walk - walk // 2 - walk // 4, 400 * k)
        dumps.append({'unix': u, 'tsc': int(1e12 + 1000 * k * RATE), 'walks': 50 * k, 'walk_ticks': walk, 'other': 0,
                      'refused': 0, 'cmd_other': 0, 'c': c})
    for k in range(1, 1500):
        frames.append([T0 + 20 * k, 10.0, 9.5])
    if mutate:
        mutate(dumps, frames)
    with open(os.path.join(d, tag + '.err'), 'w') as f:
        for x in dumps:
            f.write(f"[walkacct] unix_ms {x['unix']:.3f} tsc {x['tsc']} walks {x['walks']} walk_ticks {x['walk_ticks']} "
                    f"other {x['other']} refused {x['refused']} cmd_other {x['cmd_other']}"
                    + ''.join(f" {n} {t} {c}" for n, (t, c) in x['c'].items()) + '\n')
    with open(os.path.join(d, tag + '.frames.csv'), 'w') as f:
        f.write('\n'.join(','.join(map(str, r)) for r in frames) + '\n')
    segs = [{'guest_start_ms': g, 'guest_end_ms': g + 10000, 'sample_start_ms': T0 + g / 2 + 100,
             'sample_end_ms': T0 + g / 2 + 10100} for g in (0, 20000, 40000)]
    json.dump({'segments': segs}, open(os.path.join(d, tag + '.live.json'), 'w'))


def main():
    d = tempfile.mkdtemp(prefix='walkacct-read-', dir=os.path.join(ROOT, 'scratch'))
    fails = 0

    def case(name, mutate, want_ok, want_text=None, drop=None):
        nonlocal fails
        tag = 't' + str(abs(hash(name)) % 100000)
        write(d, tag, mutate)
        if drop:
            os.remove(os.path.join(d, tag + drop))
        r = subprocess.run([sys.executable, READER, d, tag], capture_output=True, text=True)
        ok = (r.returncode == 0) == want_ok and (want_text is None or want_text in r.stdout)
        print(('PASS ' if ok else 'FAIL ') + name)
        if not ok:
            print(r.stdout[-1500:], r.stderr[-1500:])
        fails += not ok

    def neg(ds, fr):
        ds[15]['c']['draw_ix'] = (ds[15]['c']['draw_ix'][0], 0)

    def nofr(ds, fr):
        fr[:] = [x for x in fr if not (T0 + 10000 <= x[0] <= T0 + 21000)]

    def leak(ds, fr):
        for x in ds[10:]:
            r, c = x['c']['residual']; x['c']['residual'] = (r + int(50 * RATE), c)

    def outer(ds, fr):
        for x in fr:
            x[1] = 12.0

    def gap(ds, fr):
        del ds[0:12]

    def tsc(ds, fr):
        for x in ds:
            x['tsc'] = int(1e12 + (x['unix'] - T0) * 100)
    try:
        case('valid run passes', None, True, 'valid: all checks passed')
        case('negative counter difference fails', neg, False, 'negative differences')
        case('segment with zero frames fails', nofr, False, 'no frames')
        case('categories not summing to the walk fail', leak, False, 'conservation')
        case('observer walk disagreeing with the frame log fails', outer, False, 'outer check')
        case('segment without a dump pair fails', gap, False, 'no dump pair')
        case('implausible TSC rate fails', tsc, False, 'TSC rate')
        case('missing frame log fails', None, False, 'missing', drop='.frames.csv')
    finally:
        shutil.rmtree(d, ignore_errors=True)
    if fails:
        sys.exit(f'{fails} check(s) failed')
    print('walkacct_read: all PASS')


if __name__ == '__main__':
    main()
