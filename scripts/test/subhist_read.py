r"""Checks of scripts/diag/subhist_read.py on synthetic runs: a valid run passes with the expected per-frame figures;
each failure mode exits 1 naming it.

  subhist_read.py            (no arguments; writes and removes a temporary folder under scratch/)
"""
import json
import os
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
READER = os.path.join(ROOT, 'scripts', 'diag', 'subhist_read.py')
T0 = 1_800_000_000_000.0


def write(d, tag, mutate=None):
    dumps, frames = [], []
    for k in range(31):                       # one dump a second, 50 frames a second
        f = 50 * k
        dumps.append({'unix_ms': T0 + 1000 * k, 'peek': 100 * f, 'copies': 2 * f, 'bytes': 256 * f, 'wrap': 0,
                      'z2': 3 * f, 'p1': 10 * f, 'h0': (500 * f, 2000 * f), 'w0': 0, 'x0': 0,
                      'h1.0.030C': (2 * f, 16 * f), 'h2.0.0184': (3 * f, 0), 'w1.030C': 2 * f, 'w1.0328': 2 * f,
                      'x1.030C': 2 * f, 'x1.0328': 2 * f})
    for k in range(1, 1500):
        frames.append([T0 + 20 * k, 10.0, 9.5])
    if mutate:
        mutate(dumps, frames)
    with open(os.path.join(d, tag + '.err'), 'w') as fo:
        for x in dumps:
            fo.write('[subhist] ' + ' '.join(f'{k} {v[0]} {v[1]}' if isinstance(v, tuple) else
                                             (f'{k} {v:.3f}' if k == 'unix_ms' else f'{k} {v}') for k, v in x.items()) + '\n')
    with open(os.path.join(d, tag + '.frames.csv'), 'w') as fo:
        fo.write('\n'.join(','.join(map(str, r)) for r in frames) + '\n')
    segs = [{'guest_start_ms': g, 'guest_end_ms': g + 10000, 'sample_start_ms': T0 + g / 2 + 100,
             'sample_end_ms': T0 + g / 2 + 10100} for g in (0, 20000, 40000)]
    json.dump({'segments': segs}, open(os.path.join(d, tag + '.live.json'), 'w'))


def main():
    d = tempfile.mkdtemp(prefix='subhist-read-', dir=os.path.join(ROOT, 'scratch'))
    fails = 0

    def case(name, mutate, want_ok, want_text=None, drop=None, check_json=None, log_line=None):
        nonlocal fails
        tag = 't' + str(abs(hash(name)) % 100000)
        write(d, tag, mutate)
        if log_line:
            with open(os.path.join(d, tag + '.err'), 'a') as fo:
                fo.write(log_line + '\n')
        if drop:
            os.remove(os.path.join(d, tag + drop))
        js = os.path.join(d, tag + '.out.json')
        r = subprocess.run([sys.executable, READER, d, tag, '--json', js], capture_output=True, text=True)
        ok = (r.returncode == 0) == want_ok and (want_text is None or want_text in r.stdout)
        if ok and check_json:
            ok = check_json(json.load(open(js)))
        print(('PASS ' if ok else 'FAIL ') + name)
        if not ok:
            print(r.stdout[-1500:], r.stderr[-1500:])
        fails += not ok

    def figures(j):
        s = j['segments'][0]
        s1 = s['subchannels_per_frame']['1']; s2 = s['subchannels_per_frame']['2']
        return (abs(s['copies_per_frame'] - 2) < 1e-9 and abs(s1['headers'] - 2) < 1e-9 and abs(s1['declared_words'] - 16) < 1e-9
                and abs(s1['attempted_words'] - 4) < 1e-9 and abs(s1['burst_peeks_rejected'] - 10) < 1e-9
                and abs(s2['zero_headers'] - 3) < 1e-9 and s['frames'] == 450)

    def neg(ds, fr):
        ds[15]['w1.030C'] = 0

    def nofr(ds, fr):
        fr[:] = [x for x in fr if not (T0 + 10000 <= x[0] <= T0 + 21000)]

    def over(ds, fr):
        for k, x in enumerate(ds):
            x['w1.0328'] = 1000 * k * 50

    def gap(ds, fr):
        del ds[0:12]
    try:
        case('valid run passes with the expected per-frame figures', None, True, 'valid: all checks passed', check_json=figures)
        case('negative counter difference fails', neg, False, 'negative differences')
        case('segment with zero frames fails', nofr, False, 'no frames')
        case('attempted words above declared words fail', over, False, 'attempted words')
        case('segment without a dump pair fails', gap, False, 'no dump pair')
        case('missing frame log fails', None, False, 'missing', drop='.frames.csv')
        case('truncated diagnostic snapshot fails', None, False, 'diagnostic output truncated',
             log_line='[subhist-error] output truncated or formatting failed')
        case('malformed diagnostic snapshot fails', None, False, 'INVALID:',
             log_line='[subhist] unix_ms 1 peek')
    finally:
        shutil.rmtree(d, ignore_errors=True)
    if fails:
        sys.exit(f'{fails} check(s) failed')
    print('subhist_read: all PASS')


if __name__ == '__main__':
    main()
