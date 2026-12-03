r"""Live race opening versus later segments, from one run's own outputs (m140).

  opening_read.py <pv dir> <tag> [--top N]

Reads TAG.live.json (scripts/diag/cwake_live.py: clock-aligned segments with unix endpoints), TAG.frames.csv
(GT5P_FRAME_LOG: unix ms, walk wall ms, walk CPU ms since the previous present), TAG.thr.csv (scratch poller:
unix_ms,tid,cpu_100ns,desc at about 1 Hz), TAG.err ([THREAD n] ... hosttid=, [drawprof] lines).

Per segment:
  - walk wall/CPU per frame (frames whose present falls inside the segment);
  - CPU per thread: cumulative thread CPU interpolated to the segment's unix endpoints (threads first seen inside a
    segment count from their first sample; samples about 1 s apart, so short-lived threads are under-counted);
    named by description, else [THREAD n] (guest PPU thread index), else '?';
  - RSX_DRAWPROF windows (5 s each, no timestamps of their own) placed by cumulative presented frames against the
    frame log; a window is attributed to the segment holding most of its span, and its span is printed.
"""
import argparse
import bisect
import collections
import csv
import json
import os
import re


def interp(ts, vs, t):
    i = bisect.bisect_left(ts, t)
    if i <= 0:
        return None if t < ts[0] else vs[0]
    if i >= len(ts):
        return None
    return vs[i - 1] + (vs[i] - vs[i - 1]) * (t - ts[i - 1]) / (ts[i] - ts[i - 1])


def main():
    ap = argparse.ArgumentParser(); ap.add_argument('pv'); ap.add_argument('tag'); ap.add_argument('--top', type=int, default=14)
    ap.add_argument('--json')
    a = ap.parse_args()
    p = lambda ext: os.path.join(a.pv, a.tag + ext)
    live = json.load(open(p('.live.json')))
    segs = live['segments']
    frames = [list(map(float, l.split(','))) for l in open(p('.frames.csv')) if l.strip()]
    err = open(p('.err'), errors='replace').read()
    guest = {int(m.group(2)): int(m.group(1)) for m in re.finditer(r'\[THREAD (\d+)\] host thread started, entry=0x[0-9A-F]+ hosttid=(\d+)', err)}
    # [hostthread] spurs-lane hosttid=T wid=W lane=L: a pooled lane belongs to one workload (cellSpurs.c); a tid seen
    # for two workloads is reported as ambiguous.
    lane = collections.defaultdict(set)
    for m in re.finditer(r'\[hostthread\] spurs-lane hosttid=(\d+) wid=(\d+) lane=(\d+)', err):
        lane[int(m.group(1))].add(int(m.group(2)))
    thr = collections.defaultdict(lambda: ([], [], ''))
    if os.path.exists(p('.thr.csv')):
        for r in csv.DictReader(open(p('.thr.csv'))):
            ts, vs, n = thr[int(r['tid'])]
            ts.append(float(r['unix_ms'])); vs.append(int(r['cpu_100ns']) / 1e7)
            thr[int(r['tid'])] = (ts, vs, r['desc'] or n)
    out = {'tag': a.tag, 'segments': []}
    for s in segs:
        u0, u1 = s['sample_start_ms'], s['sample_end_ms']
        f = [r for r in frames if u0 <= r[0] <= u1]
        seg = {'guest': [s['guest_start_ms'], s['guest_end_ms']], 'fps': s['fps'], 'cores': s['cores'], 'clock_wall': s['clock_wall'],
               'late': s['late_percent'], 'frames': len(f), 'walk_wall_ms': sum(r[1] for r in f) / len(f), 'walk_cpu_ms': sum(r[2] for r in f) / len(f)}
        rows = []
        for tid, (ts, vs, desc) in thr.items():
            c0 = interp(ts, vs, u0); c1 = interp(ts, vs, u1)
            if c1 is None:
                c1 = vs[-1] if ts[-1] >= u0 else None
            if c0 is None and c1 is not None:
                c0 = vs[0] if ts[0] <= u1 else None
            if c0 is None or c1 is None:
                continue
            name = desc or (f'[THREAD {guest[tid]}]' if tid in guest else '?')
            if tid in lane:
                name = 'lane-W' + ('/'.join(str(w) for w in sorted(lane[tid])) if len(lane[tid]) else '?')
            rows.append((c1 - c0, tid, name))
        wall = (u1 - u0) / 1000
        seg['threads'] = [{'tid': t, 'name': n, 'cores': c / wall} for c, t, n in sorted(rows, reverse=True)]
        by = collections.Counter()
        for c, t, n in rows:
            by[n] += c / wall
        seg['by_name'] = dict(by.most_common())
        out['segments'].append(seg)
    # drawprof windows placed by cumulative frames: window k covers presents (F_{k-1}, F_k]
    dp = [l for l in err.splitlines() if l.startswith('[drawprof]')]
    if dp:
        t_fr = [r[0] for r in frames]
        ns = [int(re.match(r'\[drawprof\] (\d+) frames:', l).group(1)) for l in dp]
        # Each window lasts 5 s of wall time but its first frame is not frame 0 of the log: choose the starting
        # frame whose consecutive window durations are closest to 5,000 ms (complete windows only).
        # Windows close on the first indexed draw after 5 s, so loading screens stretch them; only the last 8
        # (racing, draws every frame) are held to 5 s.
        def misfit(s0):
            e, c, k = 0.0, s0, 0
            for i, n in enumerate(ns):
                if c + n >= len(t_fr):
                    return float('inf')
                if i >= len(ns) - 8:
                    e += abs(t_fr[c + n] - t_fr[c] - 5000.0); k += 1
                c += n
            return e / max(k, 1)
        cand = [s0 for s0 in range(0, max(1, len(t_fr) - sum(ns[:3])))]
        start = min(cand, key=misfit)
        out['drawprof_anchor'] = {'start_frame': start, 'mean_abs_error_ms_last8': misfit(start)}
        cum = start; wins = []
        for l in dp:
            n = int(re.match(r'\[drawprof\] (\d+) frames:', l).group(1))
            st = dict((m.group(1), (float(m.group(2)), float(m.group(3)))) for m in re.finditer(r' (\w+) ([\d.]+) ms \(([\d.]+)\)', l))
            lo, hi = cum, min(cum + n, len(t_fr) - 1)
            cum += n
            if lo >= len(t_fr):
                break
            wins.append({'unix': [t_fr[lo], t_fr[hi]], 'frames': n, 'stages': st})
        for w in wins:
            best, ov = None, 0
            for i, s in enumerate(segs):
                o = min(w['unix'][1], s['sample_end_ms']) - max(w['unix'][0], s['sample_start_ms'])
                if o > ov:
                    best, ov = i, o
            w['segment'] = best; w['overlap_s'] = ov / 1000
        out['drawprof'] = wins
    # SPURS_LANE_CYC windows: "[lane-cyc] t=<unix ms at the window's end>" then per workload runs, mean lane wall and
    # CPU per run, pass time, and trampoline hops / interrupt takes summed over the window (about 5 s). A window is
    # placed in the segment that holds its end time minus 2.5 s (its middle).
    lc = []
    for l in err.splitlines():
        if not l.startswith('[lane-cyc] t='):
            continue
        t = float(re.match(r'\[lane-cyc\] t=([\d.]+)', l).group(1))
        w = {}
        for m in re.finditer(r' w(\d+): (\d+) runs, wall ([\d.]+) ms, cpu ([\d.]+) ms', l):
            w.setdefault(int(m.group(1)), {}).update(runs=int(m.group(2)), wall_ms=float(m.group(3)), cpu_ms=float(m.group(4)))
        for m in re.finditer(r' w(\d+) hops: (\d+), takes: (\d+)', l):
            w.setdefault(int(m.group(1)), {}).update(hops=int(m.group(2)), takes=int(m.group(3)))
        mid = t - 2500
        seg = next((i for i, s in enumerate(segs) if s['sample_start_ms'] <= mid < s['sample_end_ms']), None)
        lc.append({'t': t, 'segment': seg, 'w': w})
    if lc:
        out['lane_cyc'] = lc
        for i, s in enumerate(out['segments']):
            for x in (x for x in lc if x['segment'] == i):
                for k in (4, 6):
                    v = x['w'].get(k)
                    if v and 'runs' in v:
                        print(f"   lane-cyc seg {s['guest'][0]} W{k}: {v['runs']} runs, wall {v['wall_ms']:.2f} cpu {v['cpu_ms']:.2f} ms/run, "
                              f"hops {v.get('hops', 0)} ({v.get('hops', 0) / v['runs']:.0f}/run), takes {v.get('takes', 0)}")
    if a.json:
        json.dump(out, open(a.json, 'w'), indent=1)
    for i, s in enumerate(out['segments']):
        print(f"segment {s['guest'][0]}-{s['guest'][1]} ms: fps {s['fps']:.1f} cores {s['cores']:.2f} late {s['late']:.1f}% "
              f"walk {s['walk_wall_ms']:.2f} wall / {s['walk_cpu_ms']:.2f} CPU ms/f")
        print('   by name: ' + ', '.join(f'{k} {v:.2f}' for k, v in list(s['by_name'].items())[:a.top]))
        print('   threads: ' + ', '.join(f"{t['name']}/{t['tid']} {t['cores']:.2f}" for t in s['threads'][:a.top]))
        for w in out.get('drawprof', []):
            if w['segment'] == i:
                st = w['stages']
                print(f"   drawprof window {w['frames']} frames, {w['overlap_s']:.1f} s in segment: " +
                      ' '.join(f'{k} {v[0]:.2f}ms/{v[1]:.0f}' for k, v in st.items()))


if __name__ == '__main__':
    main()
