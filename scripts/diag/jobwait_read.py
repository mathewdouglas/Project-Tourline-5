r"""Read a job-list wait recorder dump (src/gt5p_jobwait.cpp): which work each wait of 0x00C3503C's loop waited for.

  jobwait_read.py <dump> [--log <run .err>] [--thread <guest name>] [--json <out>] [--top N]

For every episode (one invocation of the lifted loop func_00C350C0) that ended on the row predicate, not
left-censored and with no identity flag, the committed header writes of its line (in lock order, `seq`) are
replayed for its queue row q:
  m(t) = min(row +2 .. +0xE) after each commit; the commit is the first one taking m from below the target to at
  least the target, after the last commit at or before the episode's first call. Time from the first call to
  that commit is split by which row halfwords were below the target in each interval:
    in flight  some per-SPU marker (+4..+0xE) below the target: that SPU had job `marker` in flight; the job's
               identity (list entry, descriptor code EA) is the job event of that (line, q, spu, idx) at or before;
    unclaimed  only the +2 cursor below the target: jobs [cursor, target) not claimed by any SPU yet.
  The commit's writer (host thread, workload) and the halfword(s) it raised name the last job to finish.
  Commit to probe = the episode's end minus the commit TSC. The end is the RECORDER's own extra evaluation of the
  predicate just after gt5p_spin_pause returned, before the guest's next load: it is not the guest's observation or
  return, so this is not the guest's detection latency (an upper-bound-free probe-side interval). A commit TSC after
  the probe (within the tolerance) is flagged and reported separately, never counted as a positive delay; such
  waits' delay is excluded from the commit-to-probe distribution.
Rejected (counted, never matched by time proximity): a decrease of m inside the episode (row reset/reuse, ABA),
no commit found (before the window, dropped events, or a writer the line watch does not see), a commit more than
the tolerance after the probe evaluation, and a start state already satisfying the predicate.
Times are TSC deltas converted with the dump's measured TSC rate; they are wall intervals, not CPU.
"""
import argparse
import bisect
import collections
import json
import os
import statistics
import struct
import sys

ROW = struct.Struct('<QIIbBBBI80s')
JOB = struct.Struct('<QIIBBBBHHI4xQQ')
END = {0: 'open', 1: 'row', 2: 'status', 3: 'generation', 4: 'superseded', 5: 'censored'}
EFIELDS = ('tid k t_first t_last_pre t_last_post t_end sleep_tsc obj queue hd target gen_obj gen_q ring q n_calls '
           'c0 c1 c2 n_pause n_yield n_sleep end left bad zero').split()
HEX = {'obj', 'queue', 'hd', 'c0', 'c1', 'c2'}


def load(path):
    D = {'H': {}, 'W': {}, 'C': {}, 'G': [], 'T': [], 'S': [], 'E': []}
    with open(path) as f:
        for line in f:
            p = line.split()
            if not p:
                continue
            if p[0] == 'H':
                D['H'] = dict(kv.split('=', 1) for kv in p[1:])
            elif p[0] == 'W':
                D['W'][int(p[1])] = int(p[2], 16)
            elif p[0] == 'C':
                D['C'][int(p[1])] = (int(p[2]), int(p[3]))
            elif p[0] == 'G':
                D['G'].append((int(p[1]), int(p[2]), float(p[3])))
            elif p[0] == 'T':
                D['T'].append(dict(zip('i tid n over cont other site_over'.split(), map(int, p[1:8]))))
            elif p[0] == 'S':
                D['S'].append((int(p[1]), int(p[2], 16), int(p[3])))
            elif p[0] == 'E':
                e = {}
                for k, v in zip(EFIELDS, p[1:1 + len(EFIELDS)]):
                    e[k] = int(v, 16) if k in HEX else int(v)
                vals = [int(x) for x in p[1 + len(EFIELDS):]]
                e['row_first'], e['row_end'] = vals[:8], vals[8:16]
                D['E'].append(e)
    def binary(p):   # kept evidence may be gzipped (<dump>.rows.gz)
        if os.path.exists(p):
            return open(p, 'rb').read()
        if os.path.exists(p + '.gz'):
            import gzip
            return gzip.open(p + '.gz', 'rb').read()
        return b''
    rows = binary(path + '.rows')
    jobs = binary(path + '.jobs')
    D['rows'] = [ROW.unpack_from(rows, i) for i in range(0, len(rows) - ROW.size + 1, ROW.size)]
    D['jobs'] = [JOB.unpack_from(jobs, i) for i in range(0, len(jobs) - JOB.size + 1, JOB.size)]
    return D


def row_hw(b, q):
    return struct.unpack_from('>8H', b, 0x10 + 16 * q)


def names(log):
    """host tid -> guest/host thread name, from the run log (scripts/diag/etw_m128.py identities)."""
    if not log or not os.path.exists(log):
        return {}
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    from etw_m128 import identities
    out = {}
    for tid, lst in identities(log).items():
        out[tid] = lst[-1][2]
    return out


def pct(v, p):
    if not v:
        return 0.0
    s = sorted(v)
    return s[min(len(s) - 1, int(p / 100 * len(s)))]


def analyse(D, tol_us=50.0, thread=None, tidname=None):
    H = D['H']
    hz = float(H.get('tsc_hz') or 0)
    if hz <= 0:
        raise SystemExit('dump has no TSC rate')
    us = lambda t: t * 1e6 / hz
    tidname = tidname or {}
    hd_wid = {}
    for w, hd in D['W'].items():
        hd_wid.setdefault(hd, []).append(w)
    by_line = collections.defaultdict(list)
    for r in D['rows']:
        by_line[r[1]].append(r)
    for l in by_line.values():
        l.sort(key=lambda r: r[7])
    tsc_order_violations = sum(1 for l in by_line.values() for a, b in zip(l, l[1:]) if b[0] + int(hz * 20e-6) < a[0])
    line_tsc = {k: [r[0] for r in v] for k, v in by_line.items()}
    # job identity: (line, q, spu, idx) -> list of (seq, entry, code, flags)
    jidx = collections.defaultdict(list)
    for j in D['jobs']:
        jidx[(j[1], j[3], j[4], j[7])].append((j[2], j[10], j[11], j[5], j[0]))

    def job_at(line, q, spu, idx, seq):
        best = None
        for s, entry, code, fl, t in jidx.get((line, q, spu, idx), ()):
            if s <= seq:
                best = (entry, code, fl, t)
        return best

    out = {'episodes': 0, 'rejected': collections.Counter(), 'matched': [], 'tsc_order_violations': tsc_order_violations}
    t0w, t1w = int(H['tsc0']), int(H['tsc1'])
    for e in D['E']:
        name = tidname.get(e['tid'], str(e['tid']))
        if thread and name != thread:
            continue
        out['episodes'] += 1
        if e['left']:
            out['rejected']['left-censored (began before arming)'] += 1; continue
        if e['bad']:
            out['rejected'][f"identity flag {e['bad']}"] += 1; continue
        if e['end'] != 1:
            out['rejected'][f"ended {END.get(e['end'], e['end'])}"] += 1; continue
        ev = by_line.get(e['hd'])
        if not ev:
            out['rejected']['header line not watched or no commits'] += 1; continue
        q, target = e['q'], e['target']
        ts = line_tsc[e['hd']]
        i0 = bisect.bisect_right(ts, e['t_first']) - 1   # last commit at or before the first call (tsc order)
        # use lock order from there: the commit list is seq-sorted; ts is seq-ordered too
        start_m = min(row_hw(ev[i0][8], q)[1:]) if i0 >= 0 else min(e['row_first'][1:])
        if i0 < 0 and e['t_first'] - t0w < hz * 1e-3:
            pass
        if start_m >= target:
            out['rejected']['start state already satisfied (stale or unlogged write)'] += 1; continue
        prev = start_m; commit = None; aba = False
        segs = []   # (t_from, t_to, kind, detail)
        t_prev = e['t_first']; state = row_hw(ev[i0][8], q) if i0 >= 0 else tuple(e['row_first'])
        seq_prev = ev[i0][7] if i0 >= 0 else 0
        limit = e['t_end'] + hz * tol_us * 1e-6
        for k in range(i0 + 1, len(ev)):
            r = ev[k]
            if r[0] > limit:
                break
            hw = row_hw(r[8], q)
            m = min(hw[1:])
            segs.append((t_prev, max(t_prev, r[0]), state, seq_prev))
            if m < prev:
                aba = True
            if m >= target and prev < target:
                commit = (r, state, hw); break
            prev = m; state = hw; t_prev = max(t_prev, r[0]); seq_prev = r[7]
        if aba:
            out['rejected']['row minimum decreased inside the wait (reset/reuse)'] += 1; continue
        if not commit:
            out['rejected']['no commit reaching the target before the probe evaluation'] += 1; continue
        r, before, after = commit
        acc = collections.Counter(); lanes = collections.Counter(); bodies = collections.Counter()
        for a, b, st, sq in segs:
            dt = us(b - a)
            blk = [k for k in range(1, 8) if st[k] < target]
            infl = [k for k in blk if k >= 2]
            if infl:
                acc['in flight'] += dt
                for k in infl:
                    j = job_at(e['hd'], q, k - 2, st[k], sq)
                    code = f'{j[1] & 0xFFFFFFFF:08X}' if j and j[2] & 2 else ('entry-only' if j else 'unknown')
                    lanes[k - 2] += dt / len(infl); bodies[code] += dt / len(infl)
            else:
                acc['unclaimed'] += dt
        raised = [k for k in range(1, 8) if before[k] < target <= after[k]]
        last = []
        for k in raised:
            if k >= 2:
                j = job_at(e['hd'], q, k - 2, before[k], r[7])
                last.append({'spu': k - 2, 'idx': before[k], 'code': (f'{j[1] & 0xFFFFFFFF:08X}' if j and j[2] & 2 else None),
                             'in_flight_us': (us(r[0] - j[3]) if j else None)})
            else:
                last.append({'cursor': before[1], 'to': after[1]})
        rec = {'tid': e['tid'], 'thread': name, 'k': e['k'], 'hd': f"{e['hd']:08X}", 'wid': hd_wid.get(e['hd'], []), 'q': q,
               'target': target, 'gen': e['gen_obj'], 'obj': f"{e['obj']:08X}", 'caller': f"{e['c0']:08X}",
               'callers': [f"{e['c0']:08X}", f"{e['c1']:08X}", f"{e['c2']:08X}"],
               'wait_us': us(e['t_end'] - e['t_first']), 'to_commit_us': us(r[0] - e['t_first']),
               'commit_to_probe_us': us(e['t_end'] - r[0]), 'commit_after_probe': r[0] > e['t_end'],
               'unclaimed_us': acc['unclaimed'], 'in_flight_us': acc['in flight'],
               'lanes': {str(k): v for k, v in lanes.items()}, 'bodies': dict(bodies),
               'commit_writer_tid': r[2], 'commit_writer': tidname.get(r[2], str(r[2])), 'commit_wid': r[3],
               'last': last, 'n_calls': e['n_calls'], 'n_sleep': e['n_sleep'],
               'last_call_us': us(e['t_last_post'] - e['t_last_pre']),
               'commit_in_last_spin_call': e['t_last_pre'] <= r[0] <= e['t_last_post'],
               't_first_ms': us(e['t_first'] - t0w) / 1e3}
        out['matched'].append(rec)
    out['rejected'] = dict(out['rejected'])
    return out


def summary(D, A, tidname, top=12):
    H = D['H']; hz = float(H['tsc_hz'])
    wall = (int(H['qpc1']) - int(H['qpc0'])) / int(H['qpf'])
    L = []
    L.append(f"window replay {H['start_ms']}..{H['end_ms']} ms, wall {wall:.3f} s, clock/wall {(int(H['end_ms']) - int(H['start_ms'])) / 1e3 / wall:.3f}, "
             f"process CPU {(int(H['proc1_100ns']) - int(H['proc0_100ns'])) / 1e7 / wall:.2f} cores, mode {H['mode']}")
    L.append(f"recorder: rows {H.get('rows')} (dropped {H.get('rows_drop')}), job events {H.get('jobs')} (dropped {H.get('jobs_drop')}), "
             f"deref skipped {H.get('deref_skip')}, unknown line {H.get('unknown_line')}, VirtualQuery {H.get('vq')}, settled {H.get('settled')}, "
             f"tsc order violations {A['tsc_order_violations']}")
    G = D['G']
    gms = [g[2] for g in G]
    if G:
        L.append(f"GPU frame command-list span (RSX_GPU_TIME): {len(G)} frames sampled, counter +{int(H['gpu_n1']) - int(H['gpu_n0'])}; "
                 f"mean {statistics.mean(gms):.2f} ms, p50 {pct(gms, 50):.2f}, p95 {pct(gms, 95):.2f}, max {max(gms):.2f}; "
                 f"sum {sum(gms) / 1e3 / wall * 100:.1f}% of wall")
    L.append('waiters (target site 0x00C350C0 loop):')
    per = collections.defaultdict(list)
    for e in D['E']:
        per[e['tid']].append(e)
    for tid, es in sorted(per.items(), key=lambda kv: -sum(x['t_end'] - x['t_first'] for x in kv[1])):
        tot = sum(x['t_end'] - x['t_first'] for x in es) / hz
        ends = collections.Counter(END.get(x['end']) for x in es)
        L.append(f"  {tidname.get(tid, tid)} (host {tid}): {len(es)} waits, {tot * 1e3:.1f} ms = {tot / wall * 100:.1f}% of window wall; ends {dict(ends)}")
    for t in D['T']:
        if t['over'] or t['cont']:
            L.append(f"  thread {t['tid']}: table full {t['over']}, continued-after-done {t['cont']}")
    M = A['matched']
    L.append(f"episodes considered {A['episodes']}, matched {len(M)}, rejected {A['rejected']}")
    if not M:
        return L
    W = sum(m['wait_us'] for m in M)
    pos = [m for m in M if not m['commit_after_probe']]
    L.append(f"matched waits: {W / 1e3:.1f} ms total; unclaimed {sum(m['unclaimed_us'] for m in M) / W * 100:.1f}%, "
             f"in flight {sum(m['in_flight_us'] for m in M) / W * 100:.1f}%, commit->probe {sum(m['commit_to_probe_us'] for m in pos) / W * 100:.1f}% "
             f"(probe = recorder's extra read after the spin call, not the guest's observation; {len(M) - len(pos)} waits with the commit TSC after the probe excluded)")
    by = collections.defaultdict(list)
    for m in M:
        by[(tuple(m['wid']), m['hd'], m['q'] if False else '*', m['caller'])].append(m)
    L.append('by awaited list and caller:')
    for key, ms in sorted(by.items(), key=lambda kv: -sum(x['wait_us'] for x in kv[1]))[:top]:
        w = sum(x['wait_us'] for x in ms)
        co = [x['commit_to_probe_us'] for x in ms if not x['commit_after_probe']] or [0.0]
        L.append(f"  wid {list(key[0])} hd {key[1]} caller {key[3]}: {len(ms)} waits, {w / 1e3:.1f} ms ({w / W * 100:.1f}%); "
                 f"unclaimed {sum(x['unclaimed_us'] for x in ms) / w * 100:.0f}%, in flight {sum(x['in_flight_us'] for x in ms) / w * 100:.0f}%, "
                 f"commit->probe p50 {pct(co, 50):.0f} us p90 {pct(co, 90):.0f} max {max(co):.0f}")
    bod = collections.Counter(); lan = collections.Counter(); wr = collections.Counter(); lastb = collections.Counter()
    for m in M:
        for k, v in m['bodies'].items():
            bod[k] += v
        for k, v in m['lanes'].items():
            lan[k] += v
        wr[(m['commit_writer'], m['commit_wid'])] += 1
        for x in m['last']:
            lastb[x.get('code') or ('cursor' if 'cursor' in x else 'unknown')] += 1
    L.append('in-flight time by job code EA (descriptor +0x10 low word): ' + ', '.join(f"{k} {v / 1e3:.1f} ms" for k, v in bod.most_common(top)))
    L.append('in-flight time by SPU marker slot: ' + ', '.join(f"spu{k} {v / 1e3:.1f} ms" for k, v in lan.most_common()))
    L.append('commit writers (thread, workload): ' + ', '.join(f"{k[0]}/w{k[1]} {v}" for k, v in wr.most_common(top)))
    L.append('last job to finish, by code: ' + ', '.join(f"{k} {v}" for k, v in lastb.most_common(top)))
    co = [m['commit_to_probe_us'] for m in pos] or [0.0]
    neg = [m['commit_to_probe_us'] for m in M if m['commit_after_probe']]
    lc = [m['last_call_us'] for m in M]
    L.append(f"commit->probe (NOT guest detection latency): p50 {pct(co, 50):.0f} us, p90 {pct(co, 90):.0f}, p99 {pct(co, 99):.0f}, max {max(co):.0f}; "
             f"commit inside the last spin call {sum(m['commit_in_last_spin_call'] for m in M)}/{len(M)}; last spin call p50 {pct(lc, 50):.0f} us")
    L.append(f"FLAGGED commit TSC after the probe (within tolerance, not a delay): {len(neg)} waits, " +
             (f"{min(neg):.1f}..{max(neg):.1f} us" if neg else 'none'))
    return L


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('dump')
    ap.add_argument('--log'); ap.add_argument('--thread'); ap.add_argument('--json'); ap.add_argument('--top', type=int, default=12)
    ap.add_argument('--tol-us', type=float, default=50.0)
    a = ap.parse_args()
    D = load(a.dump)
    tn = names(a.log)
    A = analyse(D, a.tol_us, a.thread, tn)
    print('\n'.join(summary(D, A, tn, a.top)))
    if a.json:
        json.dump({'header': D['H'], 'analysis': A}, open(a.json, 'w'), indent=1)


if __name__ == '__main__':
    main()
