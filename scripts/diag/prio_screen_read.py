"""Read the four priority-screen runs (src/gt5p_prio_screen.cpp) and apply the predeclared reading.

  prio_screen_read.py <pv dir> --noop0 TAG --active0 TAG --active1 TAG --noop1 TAG [--json out.json]

Per run it checks validity (10 clip lines + end-restore, one matching thread, requested == effective at each, host
tid == the run log's own binding of the guest thread, no abort) and, per clip k of replay [2000+3000k, 5000+3000k):
clock/wall from the route's clock log (unix ms vs replay ms, interpolated), FPS from the frame log over the same wall
interval, and CPU per replay second from the process CPU logged at the boundaries.
Active comparison d_k = clock/wall in the run where clip k ran at normal minus the run where it ran at the default.
Null n_k = clock/wall(noop0, k) - clock/wall(noop1, k); spread = max |n_k|.
Support: d_k > 0 in >= 8 of 10 AND mean d > spread. Against: d_k < 0 in >= 8 AND mean d < -spread. Else inconclusive.
Clips are not independent replicates; adjacent clips carry over.
"""
import argparse
import csv
import json
import os
import re

RX = re.compile(r'^\[prio-screen\] (\S+) clip=(-?\d+) replay_ms=(-?\d+) qpc=(\d+) mode=(\S+) phase=(\d) active=(\d) '
                r'matches=(-?\d+) hosttid=(\d+) guest_prio=(-?\d+) requested=(-?\d+) effective=(-?\d+) '
                r'guest_calls=(-?\d+) proc_cpu_ms=(\d+)')


def binding(err, name):
    created = {}; host = None
    for line in open(err, errors='replace'):
        m = re.match(r'^\[SYS\] sys_ppu_thread_create tid=(\d+) name="([^"]*)"', line)
        if m:
            created[int(m.group(1))] = m.group(2); continue
        m = re.match(r'^\[THREAD (\d+)\] host thread started.*hosttid=(\d+)', line)
        if m and created.get(int(m.group(1))) == name:
            host = int(m.group(2))
    return host


def interp(rows, ms):
    for (u0, r0), (u1, r1) in zip(rows, rows[1:]):
        if r0 <= ms <= r1 and r1 > r0:
            return u0 + (u1 - u0) * (ms - r0) / (r1 - r0)
    return None


def run(pv, tag, start=2000, length=3000, count=10, name='9qstY'):
    err = os.path.join(pv, tag + '.err')
    ev = [RX.match(l) for l in open(err, errors='replace')]
    ev = [m for m in ev if m]
    probs = []
    clips = [m for m in ev if m.group(1) == 'clip']
    ends = [m for m in ev if m.group(1) == 'end-restore']
    if [int(m.group(2)) for m in clips] != list(range(count)):
        probs.append(f'clip lines {[int(m.group(2)) for m in clips]}')
    if len(ends) != 1:
        probs.append(f'{len(ends)} end-restore lines')
    if any(m.group(1) == 'abort-restore' for m in ev) or 'stopped:' in open(err, errors='replace').read():
        probs.append('aborted')
    for m in clips + ends:
        if int(m.group(8)) != 1:
            probs.append(f'matches={m.group(8)} at clip {m.group(2)}')
        if m.group(11) != m.group(12):
            probs.append(f'requested {m.group(11)} != effective {m.group(12)} at clip {m.group(2)}')
    host = binding(err, name)
    tids = {int(m.group(9)) for m in clips + ends}
    if host is None or tids != {host}:
        probs.append(f'host tid {sorted(tids)} vs log binding {host}')
    rows = [(int(r['unix_ms']), int(r['replay_ms'])) for r in csv.DictReader(open(os.path.join(pv, tag + '.clock.csv')))]
    frames = [float(l.split(',')[0]) for l in open(os.path.join(pv, tag + '.frames.csv')) if l[:1].isdigit()]
    bounds = clips + ends
    per = []
    for k in range(count):
        a, b = start + k * length, start + (k + 1) * length
        u0, u1 = interp(rows, a), interp(rows, b)
        rec = {'clip': k, 'active': int(clips[k].group(7)) if k < len(clips) else None}
        if u0 is None or u1 is None:
            rec['missing'] = True; per.append(rec); continue
        wall = (u1 - u0) / 1000.0
        n = sum(1 for f in frames if u0 <= f < u1)
        rec.update(clock_wall=(b - a) / 1000.0 / wall, fps=n / wall, frames_per_replay_s=n / ((b - a) / 1000.0))
        if k + 1 < len(bounds):
            dcpu = int(bounds[k + 1].group(14)) - int(bounds[k].group(14))
            drep = int(bounds[k + 1].group(3)) - int(bounds[k].group(3))
            rec['cpu_s_per_replay_s'] = (dcpu / 1000.0) / (drep / 1000.0) if drep > 0 else None
            rec['guest_prio_calls'] = int(bounds[k + 1].group(13)) - int(bounds[k].group(13))
        per.append(rec)
    rj = os.path.join(pv, tag + '.replay.json')
    whole = json.load(open(rj, encoding='utf-8-sig')) if os.path.exists(rj) else {}
    return {'tag': tag, 'valid': not probs, 'problems': probs, 'host_tid': host, 'clips': per,
            'whole': {k: whole.get(k) for k in ('clock_ratio', 'process_cpu_per_sim_second', 'exe_sha256')}}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('pv')
    for k in ('noop0', 'active0', 'active1', 'noop1'):
        ap.add_argument('--' + k, required=True)
    ap.add_argument('--json')
    a = ap.parse_args()
    R = {k: run(a.pv, getattr(a, k)) for k in ('noop0', 'active0', 'active1', 'noop1')}
    for k, r in R.items():
        print(f"{k:8s} {r['tag']:10s} valid={r['valid']} {'; '.join(r['problems'])} whole clock {r['whole']['clock_ratio']} "
              f"cpu/rep-s {r['whole']['process_cpu_per_sim_second']} exe {str(r['whole']['exe_sha256'])[:8]}")
    print(f"\n{'clip':>4} | {'noop0':>6} {'noop1':>6} {'n_k':>7} | {'normal':>6} {'default':>7} {'d_k':>7} | "
          f"{'fps N':>6} {'fps D':>6} | {'cpu N':>6} {'cpu D':>6} | {'fps n0':>6} {'fps n1':>6}")
    d, n, out = [], [], []
    for k in range(10):
        c = {x: R[x]['clips'][k] for x in R}
        norm = c['active0'] if k % 2 == 0 else c['active1']
        dflt = c['active1'] if k % 2 == 0 else c['active0']
        ok = all('clock_wall' in v for v in c.values())
        if not ok:
            print(f'{k:4d} | missing data'); continue
        nk = c['noop0']['clock_wall'] - c['noop1']['clock_wall']
        dk = norm['clock_wall'] - dflt['clock_wall']
        n.append(nk); d.append(dk)
        f = lambda v, key: (f"{v[key]:6.3f}" if v.get(key) is not None else '     -')
        print(f"{k:4d} | {c['noop0']['clock_wall']:6.3f} {c['noop1']['clock_wall']:6.3f} {nk:+7.3f} | "
              f"{norm['clock_wall']:6.3f} {dflt['clock_wall']:7.3f} {dk:+7.3f} | {norm['fps']:6.1f} {dflt['fps']:6.1f} | "
              f"{f(norm, 'cpu_s_per_replay_s')} {f(dflt, 'cpu_s_per_replay_s')} | {c['noop0']['fps']:6.1f} {c['noop1']['fps']:6.1f}")
        out.append({'clip': k, 'n_k': nk, 'd_k': dk, 'normal': norm, 'default': dflt, 'noop0': c['noop0'], 'noop1': c['noop1']})
    valid = all(r['valid'] for r in R.values()) and len(d) == 10
    spread = max(abs(x) for x in n) if n else None
    mean = sum(d) / len(d) if d else None
    pos = sum(1 for x in d if x > 0); neg = sum(1 for x in d if x < 0)
    if not valid:
        verdict = 'invalid (see problems); no reading'
    elif pos >= 8 and mean > spread:
        verdict = 'support'
    elif neg >= 8 and mean < -spread:
        verdict = 'against'
    else:
        verdict = 'inconclusive'
    print(f"\nd_k > 0 in {pos}/10, < 0 in {neg}/10; mean d {mean:+.4f}; null spread max|n_k| {spread:.4f}; verdict: {verdict}")
    fpsd = [o['normal']['fps'] - o['default']['fps'] for o in out]
    cpud = [o['normal']['cpu_s_per_replay_s'] - o['default']['cpu_s_per_replay_s'] for o in out
            if o['normal'].get('cpu_s_per_replay_s') is not None and o['default'].get('cpu_s_per_replay_s') is not None]
    print(f"FPS normal-default: mean {sum(fpsd)/len(fpsd):+.2f}, lower in {sum(1 for x in fpsd if x < 0)}/10; "
          f"CPU per replay s normal-default: mean {sum(cpud)/max(len(cpud),1):+.3f} over {len(cpud)} clips, higher in {sum(1 for x in cpud if x > 0)}")
    if a.json:
        json.dump({'runs': R, 'comparison': out, 'positive': pos, 'negative': neg, 'mean_d': mean, 'null_spread': spread,
                   'verdict': verdict}, open(a.json, 'w'), indent=1)


if __name__ == '__main__':
    main()
