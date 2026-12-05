r"""FIFO subchannel histogram (src/gt5p_subhist.cpp) over clock-aligned segments.

  subhist_read.py <pv dir> <tag> [--json OUT] [--top 20] [--slack-words 4096]

Segments come from TAG.live.json (scripts/diag/cwake_live.py; guest 2-12/12-22/22-32 s with unix endpoints). For
each segment the first dump at or after its start and the last at or before its end are differenced; frames are the
presents in TAG.frames.csv inside that interval. Reported per frame, by subchannel: true headers, data-less headers,
declared data words, general-body words attempted, words handed to gcm_2d_method, rejected burst peeks; NV0039
copies and bytes; the largest (subchannel, type, method) header and word entries.

Checks; any failure is printed and the exit status is 1 (numbers still printed, marked INVALID):
  - the files exist, dumps and segments exist, every segment has a dump pair and at least one frame;
  - no counter decreases between consecutive dumps inside a segment;
  - per subchannel 1-7: attempted words <= declared words + slack, and gcm_2d_method words <= attempted words + slack
    (each dump can split one walk; --slack-words);
  - copies <= BUFFER_NOTIFY words handed to gcm_2d_method on subchannel 1 (+ slack).
"""
import argparse
import json
import os
import sys


def parse(line):
    t = line.split()[1:]
    d = {}
    i = 0
    while i < len(t):
        k = t[i]
        if k.startswith('h'):
            d[k] = (int(t[i + 1]), int(t[i + 2])); i += 3
        else:
            d[k] = float(t[i + 1]) if k == 'unix_ms' else int(t[i + 1]); i += 2
    return d


def dumps(path):
    lines = list(open(path, errors='replace'))
    if any(l.startswith('[subhist-error]') for l in lines):
        raise ValueError('diagnostic output truncated or formatting failed')
    return [parse(l) for l in lines if l.startswith('[subhist] unix_ms')]


def val(d, k):
    v = d.get(k, 0)
    return v if isinstance(v, tuple) else (v,)


def diff(a, b):
    out = {}
    for k in set(a) | set(b):
        if k == 'unix_ms':
            continue
        x, y = val(a, k), val(b, k)
        if len(x) != len(y):
            x = x + (0,) * (len(y) - len(x)); y = y + (0,) * (len(x) - len(y))
        out[k] = tuple(q - p for p, q in zip(x, y))
    return out


def segment(s, ds, frames, a):
    errs = []
    r = {'guest': [s['guest_start_ms'], s['guest_end_ms']]}
    d0 = next((d for d in ds if d['unix_ms'] >= s['sample_start_ms']), None)
    d1 = next((d for d in reversed(ds) if d['unix_ms'] <= s['sample_end_ms']), None)
    if not d0 or not d1 or d1['unix_ms'] <= d0['unix_ms']:
        return r, ['no dump pair inside the segment']
    n = sum(1 for x in frames if d0['unix_ms'] < x[0] <= d1['unix_ms'])
    if not n:
        errs.append('no frames in the covered interval')
    inside = [d for d in ds if d0['unix_ms'] <= d['unix_ms'] <= d1['unix_ms']]
    neg = sorted({k for x, y in zip(inside, inside[1:]) for k, v in diff(x, y).items() if min(v) < 0})
    if neg:
        errs.append(f'negative differences: {neg[:10]}')
    dd = diff(d0, d1)
    nn = max(n, 1)
    g = lambda k, j=0: ((dd.get(k) or ()) + (0, 0))[j]
    subs = {}
    for sc in range(1, 8):
        hk = [k for k in dd if k.startswith(f'h{sc}.')]
        row = {'headers': sum(g(k) for k in hk), 'declared_words': sum(g(k, 1) for k in hk), 'zero_headers': g(f'z{sc}'),
               'attempted_words': sum(g(k) for k in dd if k.startswith(f'w{sc}.')),
               'x2d_words': sum(g(k) for k in dd if k.startswith(f'x{sc}.')), 'burst_peeks_rejected': g(f'p{sc}')}
        if any(row.values()):
            subs[sc] = row
            if row['attempted_words'] > row['declared_words'] + a.slack_words:
                errs.append(f'subchannel {sc}: attempted words {row["attempted_words"]} > declared {row["declared_words"]}')
            if row['x2d_words'] > row['attempted_words'] + a.slack_words:
                errs.append(f'subchannel {sc}: gcm_2d_method words {row["x2d_words"]} > attempted {row["attempted_words"]}')
    if g('copies') > g('x1.0328') + a.slack_words:
        errs.append(f"copies {g('copies')} > BUFFER_NOTIFY words {g('x1.0328')}")
    top = lambda pre: sorted(((k, g(k), g(k, 1)) for k in dd if k.startswith(pre) and len(k) > 2 and k[1] != '0'),
                             key=lambda x: -x[1])[:a.top]
    r.update({'covered_s': (d1['unix_ms'] - d0['unix_ms']) / 1000, 'frames': n,
              'subchannels_per_frame': {sc: {k: v / nn for k, v in row.items()} for sc, row in subs.items()},
              'subch0_headers_per_frame': g('h0') / nn, 'subch0_general_words_per_frame': g('w0') / nn,
              'copies_per_frame': g('copies') / nn, 'copy_bytes_per_frame': g('bytes') / nn,
              'burst_iterations_per_frame': g('peek') / nn, 'wrapped_methods': g('wrap'),
              'top_headers': [(k, c / nn, w / nn) for k, c, w in top('h')],
              'top_words': [(k, c / nn) for k, c, _ in top('w')], 'top_x2d': [(k, c / nn) for k, c, _ in top('x')]})
    return r, errs


def main():
    ap = argparse.ArgumentParser(); ap.add_argument('pv'); ap.add_argument('tag'); ap.add_argument('--json')
    ap.add_argument('--top', type=int, default=20); ap.add_argument('--slack-words', type=int, default=4096)
    a = ap.parse_args()
    p = lambda ext: os.path.join(a.pv, a.tag + ext)
    miss = [f'missing {a.tag}{e}' for e in ('.live.json', '.err', '.frames.csv') if not os.path.exists(p(e))]
    if miss:
        print('INVALID: ' + '; '.join(miss)); sys.exit(1)
    live = json.load(open(p('.live.json')))
    try:
        ds = dumps(p('.err'))
    except (ValueError, IndexError) as e:
        print(f'INVALID: {e}'); sys.exit(1)
    frames = [list(map(float, l.split(','))) for l in open(p('.frames.csv')) if l.strip()]
    if not ds:
        print('INVALID: no [subhist] dumps'); sys.exit(1)
    if not live.get('segments'):
        print('INVALID: no segments in live.json'); sys.exit(1)
    res, errs_all = [], []
    for s in live['segments']:
        r, errs = segment(s, ds, frames, a)
        r['errors'] = errs; res.append(r)
        errs_all += [f"guest {r['guest'][0]}-{r['guest'][1]}: {e}" for e in errs]
    if a.json:
        json.dump({'valid': not errs_all, 'errors': errs_all, 'segments': res}, open(a.json, 'w'), indent=1)
    for r in res:
        mark = 'INVALID ' if r['errors'] else ''
        if 'frames' not in r:
            print(f"{mark}guest {r['guest']}: {r['errors']}"); continue
        print(f"{mark}guest {r['guest'][0]}-{r['guest'][1]} ms (covered {r['covered_s']:.1f} s, {r['frames']} frames): "
              f"copies {r['copies_per_frame']:.1f}/f ({r['copy_bytes_per_frame'] / 1024:.1f} KiB/f), subch0 main-loop headers "
              f"{r['subch0_headers_per_frame']:.0f}/f, burst iterations {r['burst_iterations_per_frame']:.0f}/f")
        for sc, row in r['subchannels_per_frame'].items():
            print(f"   subch {sc}: " + ', '.join(f'{k} {v:.1f}' for k, v in row.items()))
        print('   top headers (key: count/f, declared words/f): ' + ', '.join(f'{k} {c:.1f} {w:.1f}' for k, c, w in r['top_headers']))
        print('   top attempted words: ' + ', '.join(f'{k} {c:.1f}' for k, c in r['top_words']))
        print('   top gcm_2d_method words: ' + ', '.join(f'{k} {c:.1f}' for k, c in r['top_x2d']))
    if errs_all:
        print('INVALID:\n  ' + '\n  '.join(errs_all)); sys.exit(1)
    print('valid: all checks passed')


if __name__ == '__main__':
    main()
