"""Checks of scripts/diag/fkobs_read.py on synthetic files (no game): a valid run, and each rejection."""
import json
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
READ = os.path.join(os.path.dirname(HERE), 'diag', 'fkobs_read.py')
KEYS = ('w_total w_local w_main w_noop w_first w_same w_diff w_foreign w_unread w_noop_read w_slot w_noslot t_total '
        't_misalign t_wide t_base_prog s_ivl b_ivl spans_w spans_w_slot d_total d_fail d_misalign d_slots d_slot_w '
        'd_pend_words d_draws_pend p_ivl ovf_span ovf_prog ovf_base x_thread').split()


def dump(t, k, **over):
    w = 700 * k
    v = dict.fromkeys(KEYS, 0)
    v.update(w_total=w, w_local=w, w_noop=w // 2, w_first=10, w_same=w // 2, w_diff=w - 10 - w // 2, w_unread=k,
             w_noop_read=w // 4, w_slot=w, t_total=w // 7, t_base_prog=w // 7, s_ivl=50 * k, b_ivl=20 * k, spans_w=60,
             spans_w_slot=60, d_total=300 * k, d_slots=600 * k, d_slot_w=500 * k, d_pend_words=w - k,
             d_draws_pend=200 * k, p_ivl=40 * k)
    v.update(over)
    return '[fkobs] unix_ms %.3f ' % t + ' '.join(f'{x} {v[x]}' for x in KEYS)


def case(d, name, lines, want_valid, extra=''):
    tag = name
    json.dump({'segments': [{'guest_start_ms': 0, 'guest_end_ms': 5000, 'sample_start_ms': 1000.0,
                             'sample_end_ms': 6000.0}]}, open(os.path.join(d, tag + '.live.json'), 'w'))
    open(os.path.join(d, tag + '.err'), 'w').write('\n'.join(lines) + '\n' + extra)
    open(os.path.join(d, tag + '.frames.csv'), 'w').write(''.join(f'{1000 + 20 * i + 10},16.7\n' for i in range(250)))
    q = subprocess.run([sys.executable, READ, d, tag], capture_output=True, text=True)
    ok = (q.returncode == 0) == want_valid
    print(('PASS ' if ok else 'FAIL ') + name + ('' if ok else '\n' + q.stdout[-800:] + q.stderr[-800:]))
    return ok


def main():
    d = tempfile.mkdtemp(prefix='fkread-')
    good = [dump(1000.0 + 1000 * i, i + 1) for i in range(6)]
    res = []
    try:
        res.append(case(d, 'valid', good, True))
        res.append(case(d, 'error_marker', good, False, '[fkobs-error] output truncated or formatting failed\n'))
        res.append(case(d, 'x_thread', good[:-1] + [dump(6000.0, 6, x_thread=3)], False))
        res.append(case(d, 'overflow', good[:-1] + [dump(6000.0, 6, ovf_span=1)], False))
        res.append(case(d, 'no_draws', [dump(1000.0 + 1000 * i, i + 1, d_total=0) for i in range(6)], False))
        res.append(case(d, 'negative', good[:3] + [dump(4000.0, 1)] + good[4:], False))
        res.append(case(d, 'torn_within_slack', good[:-1] + [dump(6000.0, 6, w_slot=4200 + 33)], True))
        res.append(case(d, 'unclassified', good[:-1] + [dump(6000.0, 6, w_first=10 + 300)], False))
        res.append(case(d, 'slot_beyond_slack', good[:-1] + [dump(6000.0, 6, w_slot=4200 - 300)], False))
        res.append(case(d, 'malformed', good + ['[fkobs] unix_ms 7000.0 w_total'], False))
        res.append(case(d, 'no_dumps', [], False))
    finally:
        shutil.rmtree(d, ignore_errors=True)
    if not all(res):
        sys.exit(f'{res.count(False)} case(s) failed')
    print(f'fkobs_read: all {len(res)} PASS')


if __name__ == '__main__':
    main()
