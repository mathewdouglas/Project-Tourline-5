r"""Fragment-constant patch observer (src/gt5p_fkobs.cpp) over clock-aligned segments.

  fkobs_read.py <pv dir> <tag> [--json OUT] [--interval-s 1.0]

Segments come from TAG.live.json (scripts/diag/cwake_live.py; guest 2-12/12-22/22-32 s with unix endpoints). For
each segment the first dump at or after its start and the last at or before its end are differenced; frames are the
presents in TAG.frames.csv inside that interval. Counter meanings: src/gt5p_fkobs_core.h. Reported per frame (and
as shares of inline words): transfers, words, no-op stores, first/same/different values, foreign writes, unread
overwrites, no-op after a read, slot/non-slot destinations, destination bases that are programs; draws, constant
slots read, slots ever inline-written, pending words consumed; distinct spans/bases/programs per dump interval.

Checks; any failure is printed and the exit status is 1 (numbers still printed, marked INVALID):
  - the files exist, no "[fkobs-error]" line, dumps and segments exist, every segment has a dump pair and frames;
  - no counter decreases between consecutive dumps inside a segment;
  - over the whole run: x_thread = 0 (both hooks on one thread), no table overflow, draws were hooked;
  - per segment: w_local + w_main = w_total, classified words (first + same + different) = slot + non-slot words =
    w_total (nothing unclassified), no-op-after-read <= no-op, same <= words - first. These identities hold per hook
    call, but the dump thread reads the counters one after another while the walker runs, so a dump can be torn by
    the words written meanwhile (m146-o1: 4 of 180 dumps, by at most 33 words); each identity is therefore checked
    within --slack-words (default 256) at each segment end, and the slack is reported.
"""
import argparse
import json
import os
import sys


def dumps(path):
    lines = list(open(path, errors='replace'))
    if any(l.startswith('[fkobs-error]') for l in lines):
        raise ValueError('diagnostic output truncated or formatting failed')
    out = []
    for l in lines:
        if not l.startswith('[fkobs] unix_ms'):
            continue
        t = l.split()[1:]
        if len(t) % 2:
            raise ValueError(f'malformed dump line: {l[:120]!r}')
        out.append({t[i]: float(t[i + 1]) if t[i] == 'unix_ms' else int(t[i + 1]) for i in range(0, len(t), 2)})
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
    neg = sorted({k for x, y in zip(inside, inside[1:]) for k in y if k != 'unix_ms' and y[k] < x.get(k, 0)})
    if neg:
        errs.append(f'negative differences: {neg[:10]}')
    g = {k: d1[k] - d0.get(k, 0) for k in d1 if k != 'unix_ms'}
    w = g['w_total']
    cls = g['w_first'] + g['w_same'] + g['w_diff']
    gaps = {'local+main': w - g['w_local'] - g['w_main'], 'first+same+diff': w - cls,
            'slot+noslot': w - g['w_slot'] - g['w_noslot']}
    over = {k: v for k, v in gaps.items() if abs(v) > a.slack_words}
    if over:
        errs.append(f'unclassified words beyond the torn-dump slack: {over}')
    r['identity_gaps_words'] = gaps
    if g['w_noop_read'] > g['w_noop'] or g['w_same'] > w - g['w_first']:
        errs.append('inconsistent no-op/same counts')
    nn, ww = max(n, 1), max(w, 1)
    cov = (d1['unix_ms'] - d0['unix_ms']) / 1000
    ivl = max(cov / a.interval_s, 1e-9)
    per_f = {k: g[k] / nn for k in ('t_total', 'w_total', 'd_total', 'd_slots', 'd_slot_w', 'd_pend_words',
                                    'd_draws_pend', 'w_noop_read', 'w_unread', 'w_foreign')}
    share = {k: g[k] / ww for k in ('w_local', 'w_noop', 'w_first', 'w_same', 'w_diff', 'w_foreign', 'w_unread',
                                     'w_noop_read', 'w_slot', 'w_noslot')}
    tt = max(g['t_total'], 1)
    r.update({'covered_s': cov, 'frames': n, 'per_frame': per_f, 'share_of_words': share,
              'transfers': {'misaligned_share': g['t_misalign'] / tt, 'wide_words': g['t_wide'],
                            'base_is_program_share': g['t_base_prog'] / tt},
              'distinct_per_interval': {'spans': g['s_ivl'] / ivl, 'bases': g['b_ivl'] / ivl, 'programs': g['p_ivl'] / ivl},
              'draws': {'parse_fail': g['d_fail'], 'misaligned_programs': g['d_misalign'],
                        'pending_words_consumed_per_inline_word': g['d_pend_words'] / ww},
              'spans_written_cum': d1['spans_w'], 'spans_written_that_are_slots_cum': d1['spans_w_slot']})
    return r, errs


def main():
    ap = argparse.ArgumentParser(); ap.add_argument('pv'); ap.add_argument('tag'); ap.add_argument('--json')
    ap.add_argument('--interval-s', type=float, default=1.0)
    ap.add_argument('--slack-words', type=int, default=256, help='torn-dump tolerance for the per-call identities')
    a = ap.parse_args()
    p = lambda ext: os.path.join(a.pv, a.tag + ext)
    miss = [f'missing {a.tag}{e}' for e in ('.live.json', '.err', '.frames.csv') if not os.path.exists(p(e))]
    if miss:
        print('INVALID: ' + '; '.join(miss)); sys.exit(1)
    live = json.load(open(p('.live.json')))
    try:
        ds = dumps(p('.err'))
    except (ValueError, IndexError, KeyError) as e:
        print(f'INVALID: {e}'); sys.exit(1)
    frames = [list(map(float, l.split(','))) for l in open(p('.frames.csv')) if l.strip()]
    if not ds:
        print('INVALID: no [fkobs] dumps'); sys.exit(1)
    if not live.get('segments'):
        print('INVALID: no segments in live.json'); sys.exit(1)
    last = ds[-1]
    errs_all = []
    if last.get('x_thread'):
        errs_all.append(f"hooks ran on more than one thread ({last['x_thread']})")
    ovf = {k: last[k] for k in ('ovf_span', 'ovf_prog', 'ovf_base') if last.get(k)}
    if ovf:
        errs_all.append(f'table overflow: {ovf}')
    if not last.get('d_total'):
        errs_all.append('the draw hook never fired')
    res = []
    for s in live['segments']:
        try:
            r, errs = segment(s, ds, frames, a)
        except KeyError as e:
            r, errs = {'guest': [s['guest_start_ms'], s['guest_end_ms']]}, [f'missing counter {e}']
        r['errors'] = errs; res.append(r)
        errs_all += [f"guest {r['guest'][0]}-{r['guest'][1]}: {e}" for e in errs]
    if a.json:
        json.dump({'valid': not errs_all, 'errors': errs_all, 'run_totals': last, 'segments': res}, open(a.json, 'w'), indent=1)
    for r in res:
        mark = 'INVALID ' if r['errors'] else ''
        if 'frames' not in r:
            print(f"{mark}guest {r['guest']}: {r['errors']}"); continue
        print(f"{mark}guest {r['guest'][0]}-{r['guest'][1]} ms (covered {r['covered_s']:.1f} s, {r['frames']} frames)")
        print('   per frame: ' + ', '.join(f'{k} {v:.1f}' for k, v in r['per_frame'].items()))
        print('   share of inline words: ' + ', '.join(f'{k} {v:.3f}' for k, v in r['share_of_words'].items()))
        print('   transfers: ' + ', '.join(f'{k} {v:.3f}' if isinstance(v, float) else f'{k} {v}' for k, v in r['transfers'].items()))
        print('   distinct per interval: ' + ', '.join(f'{k} {v:.0f}' for k, v in r['distinct_per_interval'].items()))
        print('   draws: ' + ', '.join(f'{k} {v:.3f}' if isinstance(v, float) else f'{k} {v}' for k, v in r['draws'].items()))
    print(f"run: spans written {last.get('spans_w')}, of them read as slots {last.get('spans_w_slot')}; "
          f"x_thread {last.get('x_thread')}; overflow {ovf or 0}")
    if errs_all:
        print('INVALID:\n  ' + '\n  '.join(errs_all)); sys.exit(1)
    print('valid: all checks passed')


if __name__ == '__main__':
    main()
