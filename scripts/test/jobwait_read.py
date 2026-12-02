"""Adversarial checks of scripts/diag/jobwait_read.py on synthetic dumps (identity, generation, order, window).

  jobwait_read.py          (no arguments; writes into a temporary folder under scratch/)

TSC rate 1 MHz, so one tick is one microsecond. Header line 0x4000 (workload 4), queue row 1 unless stated.
"""
import os
import shutil
import struct
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, os.path.join(ROOT, 'scripts', 'diag'))
import jobwait_read as R  # noqa: E402

HD = 0x4000


def rowbytes(rows):
    """rows: {q: [8 halfwords]} -> the 80 bytes +0x30..+0x7F (list pointers 0x10000 + 0x2000 q)."""
    b = bytearray(80)
    for q in range(4):
        struct.pack_into('>I', b, 4 * q, 0x10000 + 0x2000 * q)
        struct.pack_into('>8H', b, 0x10 + 16 * q, *rows.get(q, [0] + [0xFFFF] * 7))
    return bytes(b)


def write(d, name, eps, rows, jobs=(), wids=((4, HD),)):
    p = os.path.join(d, name)
    with open(p, 'w') as f:
        f.write('H mode=on start_ms=12000 end_ms=15000 qpf=1000000 qpc0=0 qpc1=3000000 tsc0=0 tsc1=3000000 tsc_hz=1000000 '
                'proc0_100ns=0 proc1_100ns=10 base=0 target_rva=0 yield=1 settled=1 threads=1 rows=0 rows_drop=0 jobs=0 '
                'jobs_drop=0 deref_skip=0 unknown_line=0 vq=0 lines=1 gpu_n0=0 gpu_n1=0 gpu_sum0=0 gpu_sum1=0 sz_row=104 sz_job=48\n')
        for w, hd in wids:
            f.write(f'W {w} {hd:08X}\n')
        for e in eps:
            v = dict(tid=1, k=0, t_last_pre=0, t_last_post=0, sleep=0, obj=0x2000, queue=0x3000, hd=HD, gen_obj=7, gen_q=7,
                     ring=1, q=1, n_calls=10, c0=0xD7AAC4, c1=0, c2=0, n_pause=10, n_yield=0, n_sleep=0, end=1, left=0, bad=0,
                     row_first=[0] * 8, row_end=[0] * 8)
            v.update(e)
            v.setdefault('t_last_pre', v['t_end'] - 5); v.setdefault('t_last_post', v['t_end'])
            f.write(f"E {v['tid']} {v['k']} {v['t_first']} {v['t_last_pre']} {v['t_last_post']} {v['t_end']} {v['sleep']} "
                    f"{v['obj']:08X} {v['queue']:08X} {v['hd']:08X} {v['target']} {v['gen_obj']} {v['gen_q']} {v['ring']} {v['q']} "
                    f"{v['n_calls']} {v['c0']:08X} {v['c1']:08X} {v['c2']:08X} {v['n_pause']} {v['n_yield']} {v['n_sleep']} "
                    f"{v['end']} {v['left']} {v['bad']} 0 " + ' '.join(map(str, v['row_first'] + v['row_end'])) + '\n')
    with open(p + '.rows', 'wb') as f:
        for (tsc, seq, rws, *rest) in rows:
            line = rest[0] if rest else HD
            f.write(R.ROW.pack(tsc, line, 99, 4, 0, 0, 0, seq, rowbytes(rws)))
    with open(p + '.jobs', 'wb') as f:
        for (tsc, seq, q, spu, idx, code) in jobs:
            f.write(R.JOB.pack(tsc, HD, seq, q, spu, 3, 0, idx, 0, 0x10000 + 0x2000 * q, 0x0001005000020000 + idx, code))
    return p


def run(p, **kw):
    D = R.load(p)
    return D, R.analyse(D, **kw)


def main():
    d = tempfile.mkdtemp(prefix='jwread-', dir=os.path.join(ROOT, 'scratch'))
    fails = 0

    def check(n, ok):
        nonlocal fails
        print(('PASS ' if ok else 'FAIL ') + n); fails += not ok
    F = 0xFFFF
    try:
        # 1. in flight on two lanes, commit by the second lane's retire
        p = write(d, 'simple', [dict(t_first=120, t_end=350, target=6)],
                  [(100, 1, {1: [6, 6, 4, 5, F, F, F, F]}), (200, 2, {1: [6, 6, F, 5, F, F, F, F]}), (300, 3, {1: [6, 6, F, F, F, F, F, F]})],
                  jobs=[(50, 0, 1, 0, 4, 0x1C84A4000196FF40), (60, 0, 1, 1, 5, 0x1C84A40001968CC0)])
        D, A = run(p)
        m = A['matched'][0] if A['matched'] else {}
        check('simple: commit at the retire reaching the target; split all in flight; commit->probe 50 us',
              len(A['matched']) == 1 and abs(m['to_commit_us'] - 180) < 1e-6 and abs(m['in_flight_us'] - 180) < 1e-6 and
              m['unclaimed_us'] == 0 and abs(m['commit_to_probe_us'] - 50) < 1e-6 and m['wid'] == [4])
        check('simple: in-flight time split by lane and body; last job is spu1 idx 5, code 01968CC0',
              abs(m['lanes']['0'] - (80 / 2)) < 1e-6 and abs(m['lanes']['1'] - (80 / 2 + 100)) < 1e-6 and
              abs(m['bodies']['0196FF40'] - 40) < 1e-6 and m['last'] == [{'spu': 1, 'idx': 5, 'code': '01968CC0', 'in_flight_us': 240.0}])
        # 2. only another queue row reaches the target
        p = write(d, 'wrongq', [dict(t_first=120, t_end=350, target=6)],
                  [(100, 1, {1: [6, 5, F, F, F, F, F, F], 2: [0, 5, F, F, F, F, F, F]}), (300, 2, {1: [6, 5, F, F, F, F, F, F], 2: [0, 9, F, F, F, F, F, F]})])
        D, A = run(p)
        check('wrong queue row: not matched', not A['matched'] and A['rejected'].get('no commit reaching the target before the probe evaluation') == 1)
        # 3. ABA: the row is reset and refilled inside the wait
        p = write(d, 'aba', [dict(t_first=120, t_end=450, target=6)],
                  [(100, 1, {1: [6, 5, F, F, F, F, F, F]}), (200, 2, {1: [0, 0, F, F, F, F, F, F]}), (300, 3, {1: [6, 6, F, F, F, F, F, F]})])
        D, A = run(p)
        check('reset/reuse inside the wait: rejected, not matched by time', not A['matched'] and A['rejected'].get('row minimum decreased inside the wait (reset/reuse)') == 1)
        # 4. start already satisfied
        p = write(d, 'stale', [dict(t_first=120, t_end=150, target=6)], [(100, 1, {1: [6, 6, F, F, F, F, F, F]})])
        D, A = run(p)
        check('start state already satisfying: rejected', not A['matched'] and len(A['rejected']) == 1 and 'start state' in list(A['rejected'])[0])
        # 5. commit after the probe evaluation: beyond tolerance rejected, within tolerance matched and flagged
        p = write(d, 'late', [dict(t_first=120, t_end=300, target=6)], [(100, 1, {1: [6, 5, F, F, F, F, F, F]}), (400, 2, {1: [6, 6, F, F, F, F, F, F]})])
        D, A = run(p)
        check('commit 100 us after the probe (tol 50): rejected', not A['matched'])
        p = write(d, 'late2', [dict(t_first=120, t_end=300, target=6)], [(100, 1, {1: [6, 5, F, F, F, F, F, F]}), (320, 2, {1: [6, 6, F, F, F, F, F, F]})])
        D, A = run(p)
        check('commit 20 us after the probe: matched, flagged (not a delay)', len(A['matched']) == 1 and A['matched'][0]['commit_after_probe'])
        # 6. left-censored and identity flags
        p = write(d, 'left', [dict(t_first=120, t_end=350, target=6, left=1), dict(tid=2, t_first=120, t_end=350, target=6, bad=4),
                              dict(tid=3, t_first=120, t_end=350, target=6, end=5)],
                  [(100, 1, {1: [6, 5, F, F, F, F, F, F]}), (300, 2, {1: [6, 6, F, F, F, F, F, F]})])
        D, A = run(p)
        check('left-censored, identity-flagged and censored episodes: never matched',
              not A['matched'] and A['rejected'] == {'left-censored (began before arming)': 1, 'identity flag 4': 1, 'ended censored': 1})
        # 7. overlapping waits on one row, different targets
        p = write(d, 'overlap', [dict(tid=1, t_first=110, t_end=260, target=6), dict(tid=2, t_first=120, t_end=420, target=7)],
                  [(100, 1, {1: [7, 5, 5, 6, F, F, F, F]}), (250, 2, {1: [7, 7, F, 6, F, F, F, F]}), (400, 3, {1: [7, 7, F, F, F, F, F, F]})])
        D, A = run(p)
        mm = {m['tid']: m for m in A['matched']}
        check('overlapping waiters: each matched to its own commit', len(mm) == 2 and abs(mm[1]['to_commit_us'] - 140) < 1e-6 and abs(mm[2]['to_commit_us'] - 280) < 1e-6)
        # 8. unclaimed then in flight
        p = write(d, 'unclaimed', [dict(t_first=100, t_end=420, target=6)],
                  [(90, 1, {1: [4, 4, F, F, F, F, F, F]}), (200, 2, {1: [6, 5, 4, F, F, F, F, F]}), (210, 3, {1: [6, 6, 4, 5, F, F, F, F]}),
                   (300, 4, {1: [6, 6, F, 5, F, F, F, F]}), (400, 5, {1: [6, 6, F, F, F, F, F, F]})])
        D, A = run(p)
        m = A['matched'][0] if A['matched'] else {}
        check('unclaimed then in flight: 100 us unclaimed, 200 us in flight',
              m and abs(m['unclaimed_us'] - 100) < 1e-6 and abs(m['in_flight_us'] - 200) < 1e-6)
        # 9. lock order beats TSC order (TSCs of different cores 1 us apart)
        p = write(d, 'order', [dict(t_first=100, t_end=420, target=6)],
                  [(90, 1, {1: [6, 5, 5, F, F, F, F, F]}), (301, 2, {1: [6, 6, 5, F, F, F, F, F]}), (300, 3, {1: [6, 6, F, F, F, F, F, F]})])
        D, A = run(p)
        check('commits replayed in lock order (seq), not TSC order: no false reset, commit at seq 3',
              len(A['matched']) == 1 and abs(A['matched'][0]['to_commit_us'] - 200) < 1e-6)
        # 10. no commit before the first call inside the window: start from the episode's own row read
        p = write(d, 'noprior', [dict(t_first=100, t_end=420, target=6, row_first=[6, 5, F, F, F, F, F, F])], [(300, 1, {1: [6, 6, F, F, F, F, F, F]})])
        D, A = run(p)
        check('no earlier commit in the window: start state from the episode row read', len(A['matched']) == 1)
        # 11. header line not watched
        p = write(d, 'unwatched', [dict(t_first=100, t_end=420, target=6, hd=0x5000)], [(300, 1, {1: [6, 6, F, F, F, F, F, F]})])
        D, A = run(p)
        check('unwatched header: rejected', not A['matched'] and 'header line not watched or no commits' in A['rejected'])
        # 12. commits on another line never count
        p = write(d, 'otherline', [dict(t_first=100, t_end=420, target=6, row_first=[6, 5, F, F, F, F, F, F])],
                  [(300, 1, {1: [6, 6, F, F, F, F, F, F]}, 0x4080)])
        D, A = run(p)
        check('commits of another header line: not matched', not A['matched'])
    finally:
        shutil.rmtree(d, ignore_errors=True)
    if fails:
        sys.exit(f'{fails} check(s) failed')
    print('jobwait_read: all PASS')


if __name__ == '__main__':
    main()
