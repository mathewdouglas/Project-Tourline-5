r"""FIFO walk accounting (src/gt5p_walkacct.cpp) over clock-aligned segments.

  walkacct_read.py <pv dir> <tag> [--json OUT] [--sum-tol-ms 2] [--sum-tol-pct 0.5] [--outer-tol-pct 3]

Segments come from TAG.live.json (scripts/diag/cwake_live.py; guest 2-12/12-22/22-32 s with unix endpoints). The
observer prints cumulative counters about every second; for each segment this takes the first dump at or after its
start and the last at or before its end (so the covered interval lies inside the segment and is printed), and
differences them. TSC ticks become ms with the rate between those two dumps (TSC against UTC). Frames are the
presents in TAG.frames.csv (GT5P_FRAME_LOG) inside the same interval, and their logged walk wall/CPU are summed there.

Checks; any failure is printed and the exit status is 1 (the numbers are still printed, marked INVALID):
  - every segment has a dump pair inside it and at least one frame;
  - no counter decreases between any two consecutive dumps inside the segment (a restarted or corrupted observer);
  - the TSC rate between the dumps is plausible (0.5-8 ticks per ns);
  - conservation: the sum of all categories equals the whole-walk total within the partial walks a dump can cut
    (each dump is racy against the walker: at most one walk is open at either end), --sum-tol-ms or --sum-tol-pct;
  - outer check: the whole-walk total agrees with the frame log's walk wall over the same interval (both bracket
    the same call) within --outer-tol-pct.
Older dumps (m143, eight categories) read with the missing categories as absent.
"""
import argparse
import json
import os
import re
import sys

CATS = ('residual', 'draw_ix', 'draw_arr', 'draw_imm', 'clear', 'state', 'tex', 'frame', 'lock', 'flip', 'tail',
        'm_xconst', 'm_xprog', 'm_draw', 'm_vtxarr', 'm_vtximm', 'm_tex', 'm_frag', 'm_surf', 'm_sync', 'm_report',
        'm_subch', 'm_state')
SCAL = ('tsc', 'walks', 'walk_ticks', 'other', 'refused', 'cmd_other')


def dumps(path):
    out = []
    for l in open(path, errors='replace'):
        if not l.startswith('[walkacct] unix_ms'):
            continue
        d = {'unix': float(re.search(r'unix_ms ([\d.]+)', l).group(1))}
        for k in SCAL:
            m = re.search(rf' {k} (\d+)', l)
            if m:
                d[k] = int(m.group(1))
        for m in re.finditer(r' (' + '|'.join(CATS) + r') (\d+) (\d+)', l):
            d[m.group(1)] = (int(m.group(2)), int(m.group(3)))
        out.append(d)
    return out


def segment(s, ds, frames, a):
    errs = []
    r = {'guest': [s['guest_start_ms'], s['guest_end_ms']]}
    d0 = next((d for d in ds if d['unix'] >= s['sample_start_ms']), None)
    d1 = next((d for d in reversed(ds) if d['unix'] <= s['sample_end_ms']), None)
    if not d0 or not d1 or d1['unix'] <= d0['unix']:
        return r, ['no dump pair inside the segment']
    fr = [x for x in frames if d0['unix'] < x[0] <= d1['unix']]
    n = len(fr)
    if n == 0:
        errs.append('no frames in the covered interval')
    inside = [d for d in ds if d0['unix'] <= d['unix'] <= d1['unix']]
    neg = set()
    for x, y in zip(inside, inside[1:]):          # every consecutive pair, not only the endpoints
        neg |= {k for k in SCAL if k in x and k in y and y[k] < x[k]}
        neg |= {c for c in CATS if c in x and c in y and (y[c][0] < x[c][0] or y[c][1] < x[c][1])}
    neg = sorted(neg)
    if [c for c in CATS if (c in d0) != (c in d1)]:
        errs.append('category set differs between the two dumps')
    if neg:
        errs.append(f'negative differences: {neg}')
    dt = d1['unix'] - d0['unix']
    tpms = (d1['tsc'] - d0['tsc']) / dt
    if not 0.5e6 <= tpms <= 8e6:
        errs.append(f'implausible TSC rate {tpms / 1e6:.3f} ticks/ns')
    nn = max(n, 1)
    walk_ms = (d1['walk_ticks'] - d0['walk_ticks']) / tpms
    fl_wall = sum(x[1] for x in fr)
    r.update({'covered_unix': [d0['unix'], d1['unix']], 'covered_s': dt / 1000, 'frames': n,
              'walks': d1['walks'] - d0['walks'], 'walk_ms': walk_ms, 'walk_ms_per_frame': walk_ms / nn,
              'framelog_walk_wall_ms_per_frame': fl_wall / nn, 'framelog_walk_cpu_ms_per_frame': sum(x[2] for x in fr) / nn,
              'tsc_ticks_per_ns': tpms / 1e6, 'cats': {}})
    for k in ('other', 'refused', 'cmd_other'):
        if k in d0 and k in d1:
            r[k] = d1[k] - d0[k]
    tot = 0.0
    for c in CATS:
        if c not in d1 or c not in d0:
            continue
        t = (d1[c][0] - d0[c][0]) / tpms; tot += t
        calls = d1[c][1] - d0[c][1]
        r['cats'][c] = {'ms': t, 'ms_per_frame': t / nn, 'calls_per_frame': calls / nn,
                        'us_per_call': 1000 * t / calls if calls else None}
    r['sum_cats_ms'] = tot; r['sum_cats_ms_per_frame'] = tot / nn
    tol = max(a.sum_tol_ms, walk_ms * a.sum_tol_pct / 100)
    r['sum_minus_walk_ms'] = tot - walk_ms
    if abs(tot - walk_ms) > tol:
        errs.append(f'conservation: categories {tot:.2f} ms vs walk {walk_ms:.2f} ms (tolerance {tol:.2f})')
    if n and fl_wall > 0:
        r['observer_vs_framelog_pct'] = 100 * (walk_ms - fl_wall) / fl_wall
        if abs(r['observer_vs_framelog_pct']) > a.outer_tol_pct:
            errs.append(f"outer check: observer walk {walk_ms:.1f} ms vs frame log {fl_wall:.1f} ms "
                        f"({r['observer_vs_framelog_pct']:+.2f}%, tolerance {a.outer_tol_pct}%)")
    elif n:
        errs.append('frame log has no walk wall in the interval')
    return r, errs


def main():
    ap = argparse.ArgumentParser(); ap.add_argument('pv'); ap.add_argument('tag'); ap.add_argument('--json')
    ap.add_argument('--sum-tol-ms', type=float, default=2.0); ap.add_argument('--sum-tol-pct', type=float, default=0.5)
    ap.add_argument('--outer-tol-pct', type=float, default=3.0)
    a = ap.parse_args()
    p = lambda ext: os.path.join(a.pv, a.tag + ext)
    errs_all = []
    for ext in ('.live.json', '.err', '.frames.csv'):
        if not os.path.exists(p(ext)):
            errs_all.append(f'missing {a.tag}{ext}')
    if errs_all:
        print('INVALID: ' + '; '.join(errs_all)); sys.exit(1)
    live = json.load(open(p('.live.json')))
    ds = dumps(p('.err'))
    frames = [list(map(float, l.split(','))) for l in open(p('.frames.csv')) if l.strip()]
    if not ds:
        print('INVALID: no [walkacct] dumps'); sys.exit(1)
    if not live.get('segments'):
        print('INVALID: no segments in live.json'); sys.exit(1)
    res = []
    for s in live['segments']:
        r, errs = segment(s, ds, frames, a)
        r['errors'] = errs
        res.append(r)
        errs_all += [f"guest {r['guest'][0]}-{r['guest'][1]}: {e}" for e in errs]
    if a.json:
        json.dump({'valid': not errs_all, 'errors': errs_all, 'segments': res}, open(a.json, 'w'), indent=1)
    for r in res:
        mark = 'INVALID ' if r['errors'] else ''
        if 'cats' not in r:
            print(f"{mark}guest {r['guest'][0]}-{r['guest'][1]}: {r['errors']}"); continue
        nn = max(r['frames'], 1)
        print(f"{mark}guest {r['guest'][0]}-{r['guest'][1]} ms (covered {r['covered_s']:.1f} s, {r['frames']} frames, "
              f"{r['walks'] / nn:.1f} walks/frame): walk {r['walk_ms_per_frame']:.2f} ms/f (frame log wall "
              f"{r['framelog_walk_wall_ms_per_frame']:.2f}, CPU {r['framelog_walk_cpu_ms_per_frame']:.2f}); categories sum "
              f"{r['sum_cats_ms_per_frame']:.2f}; refused {r.get('refused', '-')}, cmd_other {r.get('cmd_other', '-')}, other {r.get('other', '-')}")
        print('   ' + ', '.join(f"{c} {v['ms_per_frame']:.2f} ms ({v['calls_per_frame']:.0f}"
                                + (f", {v['us_per_call']:.2f} us" if v['us_per_call'] else '') + ')'
                                for c, v in r['cats'].items() if v['ms'] or v['calls_per_frame']))
    if errs_all:
        print('INVALID:\n  ' + '\n  '.join(errs_all)); sys.exit(1)
    print('valid: all checks passed')


if __name__ == '__main__':
    main()
