r"""FIFO walk accounting (src/gt5p_walkacct.cpp) over clock-aligned segments.

  walkacct_read.py <pv dir> <tag> [--json OUT]

Segments come from TAG.live.json (scripts/diag/cwake_live.py; guest 2-12/12-22/22-32 s with unix endpoints). The
observer prints cumulative counters about every second; for each segment this takes the first dump at or after its
start and the last at or before its end (so the covered interval lies inside the segment and is printed), and
differences them. TSC ticks become ms with the rate between those two dumps (TSC against UTC). Frames are the
presents in TAG.frames.csv (GT5P_FRAME_LOG) inside the same interval, and their logged walk wall/CPU are summed there
too: the observer's whole-walk total must agree with the frame log's walk wall over the same interval (it brackets
the same call), which checks conservation against an independent outer measure.
"""
import argparse
import json
import os
import re

CATS = ('residual', 'draw_ix', 'draw_arr', 'draw_imm', 'clear', 'state', 'tex', 'frame')


def dumps(path):
    out = []
    for l in open(path, errors='replace'):
        if not l.startswith('[walkacct] unix_ms'):
            continue
        d = {'unix': float(re.search(r'unix_ms ([\d.]+)', l).group(1))}
        for k in ('tsc', 'walks', 'walk_ticks', 'other'):
            d[k] = int(re.search(rf' {k} (\d+)', l).group(1))
        for m in re.finditer(r' (' + '|'.join(CATS) + r') (\d+) (\d+)', l):
            d[m.group(1)] = (int(m.group(2)), int(m.group(3)))
        out.append(d)
    return out


def main():
    ap = argparse.ArgumentParser(); ap.add_argument('pv'); ap.add_argument('tag'); ap.add_argument('--json')
    a = ap.parse_args()
    p = lambda ext: os.path.join(a.pv, a.tag + ext)
    live = json.load(open(p('.live.json')))
    ds = dumps(p('.err'))
    frames = [list(map(float, l.split(','))) for l in open(p('.frames.csv')) if l.strip()]
    res = []
    for s in live['segments']:
        d0 = next((d for d in ds if d['unix'] >= s['sample_start_ms']), None)
        d1 = next((d for d in reversed(ds) if d['unix'] <= s['sample_end_ms']), None)
        if not d0 or not d1 or d1['unix'] <= d0['unix']:
            res.append({'guest': [s['guest_start_ms'], s['guest_end_ms']], 'error': 'no dump pair inside'}); continue
        tpms = (d1['tsc'] - d0['tsc']) / (d1['unix'] - d0['unix'])
        fr = [r for r in frames if d0['unix'] < r[0] <= d1['unix']]
        n = len(fr)
        walk_ms = (d1['walk_ticks'] - d0['walk_ticks']) / tpms
        r = {'guest': [s['guest_start_ms'], s['guest_end_ms']], 'covered_unix': [d0['unix'], d1['unix']],
             'covered_s': (d1['unix'] - d0['unix']) / 1000, 'frames': n, 'walks': d1['walks'] - d0['walks'],
             'walk_ms_per_frame': walk_ms / n, 'framelog_walk_wall_ms_per_frame': sum(x[1] for x in fr) / n,
             'framelog_walk_cpu_ms_per_frame': sum(x[2] for x in fr) / n, 'other_calls': d1['other'] - d0['other'], 'cats': {}}
        tot = 0.0
        for c in CATS:
            t = (d1[c][0] - d0[c][0]) / tpms; tot += t
            r['cats'][c] = {'ms_per_frame': t / n, 'calls_per_frame': (d1[c][1] - d0[c][1]) / n}
        r['sum_cats_ms_per_frame'] = tot / n
        res.append(r)
    if a.json:
        json.dump(res, open(a.json, 'w'), indent=1)
    for r in res:
        if 'error' in r:
            print(r['guest'], r['error']); continue
        print(f"guest {r['guest'][0]}-{r['guest'][1]} ms (covered {r['covered_s']:.1f} s, {r['frames']} frames, {r['walks'] / r['frames']:.1f} walks/frame): "
              f"walk {r['walk_ms_per_frame']:.2f} ms/f (frame log wall {r['framelog_walk_wall_ms_per_frame']:.2f}, CPU {r['framelog_walk_cpu_ms_per_frame']:.2f}); "
              f"categories sum {r['sum_cats_ms_per_frame']:.2f}")
        print('   ' + ', '.join(f"{c} {v['ms_per_frame']:.2f} ms ({v['calls_per_frame']:.0f})" for c, v in r['cats'].items()))


if __name__ == '__main__':
    main()
